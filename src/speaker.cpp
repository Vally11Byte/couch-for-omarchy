#include "speaker.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>

#include <algorithm>

namespace {
QString modelPath(const QString &voice) { return Speaker::directory() + "/voices/" + voice + ".onnx"; }
QString program() { return Speaker::directory() + "/env/bin/piper"; }

int sampleRate(const QString &voice) {
    QFile file(modelPath(voice) + ".json");
    if (!file.open(QIODevice::ReadOnly))
        return 22050;
    return QJsonDocument::fromJson(file.readAll()).object().value("audio").toObject().value("sample_rate").toInt(22050);
}
}

Speaker::Speaker(QObject *parent) : QObject(parent) {
    refresh();
}

Speaker::~Speaker() {
    stop();
}

QString Speaker::directory() {
    return QDir::homePath() + "/.local/share/couch/piper";
}

QString Speaker::defaultVoice(const QString &language) {
    // Couch itself speaks Italian and English; both voices are free to use.
    return language.startsWith("it") ? "it_IT-paola-medium" : "en_US-kristin-medium";
}

QString Speaker::voiceFor(const QString &language, const QVariantList &catalog) {
    const QString family = language.section('-', 0, 0).section('_', 0, 0).toLower();
    if (family == "it" || family == "en")
        return defaultVoice(family);
    // Medium sounds well and downloads quickly; the others if there is none.
    QString best;
    int bestRank = 0;
    for (const auto &entry : catalog) {
        const auto map = entry.toMap();
        if (map.value("family").toString() != family)
            continue;
        for (const auto &voice : map.value("voices").toList()) {
            const auto v = voice.toMap();
            const int rank = QStringList{"x_low", "low", "high", "medium"}.indexOf(v.value("quality").toString()) + 1;
            if (rank > bestRank) {
                best = v.value("id").toString();
                bestRank = rank;
            }
        }
    }
    return best;
}

bool Speaker::validVoice(const QString &voice) {
    static const QRegularExpression shape(R"(\A[a-z]{2,3}_[A-Z]{2}-[A-Za-z0-9_]+-(?:x_low|low|medium|high)\z)");
    return shape.match(voice).hasMatch();
}

bool Speaker::installed(const QString &voice) {
    return validVoice(voice) && QFileInfo::exists(modelPath(voice)) && QFileInfo::exists(modelPath(voice) + ".json");
}

void Speaker::configure(bool on, const QString &voice, int speed) {
    if (on == m_on && voice == m_voice && speed == m_speed)
        return;
    if (!on)
        stop();
    m_on = on;
    m_voice = validVoice(voice) ? voice : QString();
    m_speed = speed;
    refresh();
}

void Speaker::setLanguage(const QString &language) {
    m_language = language;
    refresh();
}

void Speaker::refresh() {
    m_ready = QFileInfo(program()).isExecutable() && installed(voice());
    markInstalled();
    emit changed();
}

void Speaker::markInstalled() {
    for (auto &entry : m_languages) {
        auto language = entry.toMap();
        auto voices = language.value("voices").toList();
        for (auto &one : voices) {
            auto voice = one.toMap();
            voice["installed"] = installed(voice.value("id").toString());
            one = voice;
        }
        language["voices"] = voices;
        entry = language;
    }
}

QVariantList Speaker::parseLanguages(const QByteArray &json) {
    const auto catalog = QJsonDocument::fromJson(json).object();
    QMap<QString, QVariantMap> languages;
    QHash<QString, int> regions; // how many countries share a language
    for (auto it = catalog.begin(); it != catalog.end(); ++it) {
        if (!validVoice(it.key()))
            continue;
        const auto voice = it.value().toObject();
        const auto language = voice.value("language").toObject();
        const QString code = language.value("code").toString(), native = language.value("name_native").toString();
        if (code.isEmpty() || native.isEmpty())
            continue;
        if (!languages.contains(code)) {
            languages[code] = {{"code", code}, {"native", native},
                               {"country", language.value("country_english").toString()},
                               {"family", language.value("family").toString()}};
            ++regions[language.value("family").toString()];
        }
        qint64 bytes = 0;
        const auto files = voice.value("files").toObject();
        for (const auto &file : files)
            bytes += file.toObject().value("size_bytes").toInteger();
        QString name = voice.value("name").toString().replace('_', ' ');
        if (!name.isEmpty())
            name[0] = name[0].toUpper();
        auto voices = languages[code].value("voices").toList();
        voices << QVariantMap{{"id", it.key()}, {"name", name}, {"quality", voice.value("quality").toString()},
                              {"megabytes", int((bytes + 500000) / 1000000)}, {"installed", false}};
        languages[code]["voices"] = voices;
    }
    QVariantList result;
    for (auto language : std::as_const(languages)) {
        language["name"] = regions.value(language.value("family").toString()) > 1
            ? QString("%1 (%2)").arg(language.value("native").toString(), language.value("country").toString())
            : language.value("native").toString();
        result << language;
    }
    std::sort(result.begin(), result.end(), [](const QVariant &a, const QVariant &b) {
        return QString::localeAwareCompare(a.toMap().value("name").toString(), b.toMap().value("name").toString()) < 0;
    });
    return result;
}

void Speaker::loadLanguages() {
    if (m_loading || !m_languages.isEmpty())
        return;
    m_loading = true;
    m_failed = false;
    emit changed();
    QNetworkRequest request(QUrl("https://huggingface.co/rhasspy/piper-voices/resolve/main/voices.json"));
    request.setTransferTimeout(15000);
    auto *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_loading = false;
        if (reply->error() == QNetworkReply::NoError)
            m_languages = parseLanguages(reply->readAll());
        m_failed = m_languages.isEmpty();
        markInstalled();
        emit changed();
    });
}

void Speaker::setUp() {
    emit setupNeeded("piper:" + voice());
}

QByteArray Speaker::setupScript(const QString &voice) {
    if (!validVoice(voice))
        return {};
    // An environment of its own, so nothing of the system's Python changes.
    // Each file gets its name only once it is whole, the voice itself last.
    static const QByteArray script = R"(
dir=$HOME/.local/share/couch/piper
voice=VOICE
if [[ ! -x $dir/env/bin/piper ]]; then
  command -v uv >/dev/null || omarchy-pkg-add uv || exit
  mkdir -p "$dir" && uv venv --clear "$dir/env" && uv pip install --python "$dir/env/bin/python" 'piper-tts>=1.9.2,<2' || exit
fi
mkdir -p "$dir/voices" || exit
IFS=- read -r code name quality <<<"$voice"
address=https://huggingface.co/rhasspy/piper-voices/resolve/main/${code%%_*}/$code/$name/$quality/$voice.onnx
echo "$voice"
for end in .json ''; do
  file=$dir/voices/$voice.onnx$end
  [[ -s $file ]] && continue
  curl -fL --progress-bar -o "$file.part" "$address$end" && mv "$file.part" "$file" || exit
done
)";
    return QByteArray(script).replace("VOICE", voice.toUtf8());
}

QString Speaker::speakable(const QString &text) {
    static const QRegularExpression link(R"(\[([^\]]*)\]\([^)]*\))"), address(R"(https?://\S+)"),
        bullet(R"(^\s*(?:[-*+•]|#+)\s+)", QRegularExpression::MultilineOption), marks(R"([*`#_~|<>“”"]+)");
    QString plain = text;
    plain.replace(link, "\\1").remove(address).remove(bullet);
    // The separator between two things on screen is a pause when spoken.
    plain.replace(QString::fromUtf8("·"), ",").replace(marks, " ");
    QString result;
    for (const uint c : plain.toUcs4()) {
        const auto category = QChar::category(c);
        // Emoji and their joiners; the degree sign is a symbol too, but is read.
        if ((category == QChar::Symbol_Other && c != 0xb0) || category == QChar::Other_Format || (c >= 0xfe00 && c <= 0xfe0f)
            || (c >= 0x1f3fb && c <= 0x1f3ff))
            continue;
        result += QString::fromUcs4(reinterpret_cast<const char32_t *>(&c), 1);
    }
    static const QRegularExpression loose(R"(\s+([,.;:!?]))");
    return result.simplified().replace(loose, "\\1");
}

void Speaker::say(const QString &text) {
    if (m_on && m_ready)
        speak(text, voice(), m_speed);
}

int Speaker::naturalSpeed(const QString &voice) {
    return voice.startsWith("it_IT-") ? 80 : 100;
}

QString Speaker::sampleAddress(const QString &voice) {
    if (!validVoice(voice))
        return {};
    const QString code = voice.section('-', 0, 0);
    return QString("https://huggingface.co/rhasspy/piper-voices/resolve/main/%1/%2/%3/%4/samples/speaker_0.mp3")
        .arg(code.section('_', 0, 0), code, voice.section('-', 1, 1), voice.section('-', 2));
}

void Speaker::sample() {
    if (m_ready)
        preview(voice(), m_speed);
}

void Speaker::preview(const QString &voice, int speed) {
    if (!installed(voice) || !QFileInfo(program()).isExecutable()) {
        const QString address = sampleAddress(voice);
        stop();
        if (address.isEmpty())
            return;
        // mpv keeps the pitch at another speed, as Piper does.
        auto *player = m_player = new QProcess(this);
        const auto done = [this, player] {
            if (m_player != player)
                return; // stopped, and already put away
            m_player = nullptr;
            player->deleteLater();
        };
        connect(player, &QProcess::finished, this, done);
        connect(player, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                done();
        });
        player->start("mpv", {"--no-config", "--load-scripts=no", "--no-video", "--no-terminal", "--ytdl=no", "--length=12",
                              "--network-timeout=10", QString("--speed=%1").arg(qBound(60, speed, 160) / 100.0, 0, 'f', 2), address});
        return;
    }
    if (m_answerScope)
        m_answerScope(true);
    const QString words = tr("This is how I read my answers.");
    if (m_answerScope)
        m_answerScope(false);
    speak(words, voice, speed);
}

void Speaker::speak(const QString &text, const QString &voice, int speed) {
    stop();
    const QString words = speakable(text);
    if (words.isEmpty())
        return;
    m_piper = new QProcess(this);
    m_player = new QProcess(this);
    m_piper->setStandardErrorFile(QProcess::nullDevice());
    m_player->setStandardErrorFile(QProcess::nullDevice());
    auto *piper = m_piper, *player = m_player;
    auto done = [this, piper, player] {
        if (m_player != player)
            return; // stopped, and already put away
        m_piper = m_player = nullptr;
        piper->kill();
        piper->deleteLater();
        player->deleteLater();
    };
    connect(player, &QProcess::finished, this, done);
    connect(player, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            done();
    });
    // The sound passes through Couch rather than straight from one program
    // to the other, so it can start with a moment of silence: an output
    // PipeWire has put to sleep, a Bluetooth speaker or a TV most of all,
    // takes that long to wake, and would cut off the first words. Piper is
    // still working meanwhile, so little of it is waiting.
    connect(piper, &QProcess::readyReadStandardOutput, player, [piper, player] { player->write(piper->readAllStandardOutput()); });
    connect(piper, &QProcess::finished, player, [piper, player] {
        player->write(piper->readAllStandardOutput());
        player->closeWriteChannel();
    });
    connect(piper, &QProcess::errorOccurred, player, [player](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            player->closeWriteChannel();
    });
    const int rate = sampleRate(voice);
    player->start("pw-play", {"--raw", "--format", "s16", "--channels", "1", "--rate", QString::number(rate),
                              "--media-role", "Accessibility", "-"});
    player->write(silence(rate, 600));
    // Piper stretches each sound: twice as long is half the speed.
    piper->start(program(), {"-m", modelPath(voice), "--output-raw",
                             "--length-scale", QString::number(100.0 / qBound(60, speed, 160), 'f', 2)});
    piper->write(words.toUtf8() + '\n');
    piper->closeWriteChannel();
}

QByteArray Speaker::silence(int rate, int milliseconds) {
    // 16-bit samples, one channel: two bytes each.
    return QByteArray(qMax(0, int(qint64(rate) * milliseconds / 1000)) * 2, '\0');
}

void Speaker::stop() {
    auto *piper = m_piper, *player = m_player;
    m_piper = m_player = nullptr;
    for (auto *process : {player, piper}) {
        if (!process)
            continue;
        process->disconnect(this);
        process->kill();
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        if (process->state() == QProcess::NotRunning)
            process->deleteLater();
    }
}
