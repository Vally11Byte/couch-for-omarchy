#include "voice.h"
#include <memory>

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QVariant>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QtEndian>

#include <cmath>
#include <csignal>
#include <sys/prctl.h>
#include <fcntl.h>
#include <unistd.h>

namespace {
bool localEngine(const QString &engine) {
    // Voxtype also supports cloud backends. Use only its on-device engines.
    static const QStringList engines{"whisper", "parakeet", "moonshine", "sensevoice",
        "paraformer", "dolphin", "omnilingual", "cohere", "gguf", "openvino"};
    return engines.contains(engine);
}
}

SpeechEnd::State SpeechEnd::feed(qreal level, qint64 elapsed) {
    // Loud enough to be a voice, and not much quieter than this one so far,
    // so a room with some noise still has its pauses.
    if (level > qMax(0.2, m_loudest * 0.3)) {
        m_loudest = qMax(m_loudest, level);
        m_lastLoud = elapsed;
        ++m_loud;
    }
    if (m_loud < 3)
        return elapsed >= 6000 ? Silent : Waiting;
    return elapsed - m_lastLoud >= 1500 ? Finished : Speaking;
}

Voice::Voice(QObject *parent) : QObject(parent) {
    m_cap.setSingleShot(true);
    m_cap.setTimerType(Qt::PreciseTimer);
    connect(&m_cap, &QTimer::timeout, this, [this] { stopRecording(false); });
    // About 25 frames a second, only while listening: smooth waves.
    m_meter.setInterval(40);
    connect(&m_meter, &QTimer::timeout, this, &Voice::sampleLevel);
    m_hide.setSingleShot(true);
    m_hide.setTimerType(Qt::PreciseTimer);
    connect(&m_hide, &QTimer::timeout, this, [this] { feedback({}); });
}

Voice::~Voice() {
    if (m_recording)
        m_recording->kill();
    removeRecording();
}

void Voice::setReadiness(Readiness readiness) {
    const bool announce = m_detected && !ready() && readiness == Ready;
    m_detected = true;
    m_readiness = readiness;
    emit readinessChanged();
    if (announce)
        emit becameReady();
}

void Voice::run(const QStringList &arguments, int timeout,
                const std::function<void(bool, const QString &)> &done) {
    runChecked(arguments, timeout, [done](CommandResult result, const QString &output) {
        done(result == CommandResult::Ok, output);
    });
}

void Voice::runChecked(const QStringList &arguments, int timeout,
                       std::function<void(CommandResult, const QString &)> done) {
    auto *process = new QProcess(this);
    process->setStandardErrorFile(QProcess::nullDevice());
    auto finish = [process, done](CommandResult result) {
        process->deleteLater();
        done(result, QString::fromUtf8(process->readAllStandardOutput()));
    };
    auto timedOut = std::make_shared<bool>(false);
    connect(process, &QProcess::finished, this, [finish, timedOut](int code, QProcess::ExitStatus status) {
        finish(*timedOut ? CommandResult::TimedOut
                         : code == 0 && status == QProcess::NormalExit ? CommandResult::Ok : CommandResult::Failed);
    });
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(CommandResult::Unavailable);
    });
    QTimer::singleShot(timeout, process, [process, timedOut] {
        if (process->state() != QProcess::NotRunning) {
            *timedOut = true;
            process->kill();
        }
    });
    process->start(m_program, arguments);
}

void Voice::detect() {
    if (m_detecting) {
        m_detectAgain = true;
        return;
    }
    m_program = QStandardPaths::findExecutable(engine());
    if (m_program.isEmpty()) {
        m_language.clear();
        m_localMode.clear();
        setReadiness(Missing);
        return;
    }
    m_detecting = true;
    m_superwhisper ? detectSuperwhisper() : detectVoxtype();
}

void Voice::configure(const QString &engine, bool cloud) {
    const bool superwhisper = engine == "superwhisper";
    if (superwhisper == m_superwhisper && cloud == m_cloud)
        return;
    const bool moved = m_detected && superwhisper == m_superwhisper;
    m_superwhisper = superwhisper;
    m_cloud = cloud;
    // Never a sentence for the program or the place just left. Without the
    // signal of becoming ready: that is for a setup, not for a choice.
    if (m_recording)
        stopRecording(true);
    m_language.clear();
    m_englishOnly = m_englishModel = false;
    m_detected = false;
    m_readiness = Unconfigured;
    emit readinessChanged();
    if (moved)
        setUp();
    else
        detect();
}

void Voice::setUp() {
    if (!m_superwhisper) {
        emit setupNeeded("voxtype");
        return;
    }
    const QString program = QStandardPaths::findExecutable("superwhisper");
    if (program.isEmpty()) {
        emit setupNeeded("superwhisper");
        // Installed, it starts out with its cloud: the model comes along.
        if (!m_cloud)
            emit setupNeeded("superwhisper-local");
        return;
    }
    m_program = program;
    if (m_cloud) {
        selectMode("cloud");
        return;
    }
    run({"models", "show"}, 8000, [this](bool ok, const QString &models) {
        // Omarchy brings the program; its service may never have been set up.
        if (!ok)
            emit setupNeeded("superwhisper");
        const QString mode = superwhisperLocalMode(models);
        if (mode.isEmpty())
            emit setupNeeded("superwhisper-local");
        else
            selectMode(mode);
    });
}

void Voice::selectMode(const QString &mode) {
    run({"models", "select", mode}, 15000, [this](bool ok, const QString &) {
        if (!ok)
            feedback(tr("Could not change Superwhisper"));
        detect();
    });
}

void Voice::detectSuperwhisper() {
    run({"models", "show"}, 8000, [this](bool ok, const QString &models) {
        if (!ok || !superwhisperAllowed(superwhisperMode(models), m_cloud)) {
            finishDetection(Unconfigured);
            return;
        }
        run({"general", "show"}, 8000, [this](bool, const QString &general) {
            m_language = QJsonDocument::fromJson(general.toUtf8()).object()
                             .value("config").toObject().value("language").toString("auto");
            m_languages = superwhisperLanguages(general);
            m_englishModel = false;
            m_englishOnly = m_language.startsWith("en");
            finishDetection(Ready);
        });
    });
}

void Voice::detectVoxtype() {
    run({"config", "get", "engine"}, 4000, [this](bool ok, const QString &output) {
        if (!ok || !localEngine(output.trimmed())) {
            finishDetection(Unconfigured);
            return;
        }
        // Voxtype knows its model paths, engine/backend compatibility and
        // installed workers. A directory check would accept the wrong model.
        const bool whisper = output.trimmed() == "whisper";
        run({"config", "validate-selection"}, 4000, [this, whisper](bool valid, const QString &) {
            if (!valid || !whisper) {
                m_englishOnly = m_englishModel = false;
                m_language.clear();
                finishDetection(valid ? Ready : Unconfigured);
                return;
            }
            run({"config", "get", "whisper.model"}, 4000, [this](bool, const QString &model) {
                run({"config", "get", "whisper.language"}, 4000, [this, model](bool, const QString &language) {
                    m_englishModel = model.trimmed().endsWith(".en");
                    m_language = m_englishModel ? QString("en") : language.trimmed();
                    m_englishOnly = m_englishModel || m_language == "en";
                    finishDetection(Ready);
                });
            });
        });
    });
}

void Voice::finishDetection(Readiness readiness) {
    m_detecting = false;
    // Asked again meanwhile, perhaps for another program: this answer is old.
    if (m_detectAgain) {
        m_detectAgain = false;
        detect();
        return;
    }
    setReadiness(readiness);
}

void Voice::claimDictation(bool claim) {
    const bool was = dictation();
    m_dictationClaims = qMax(0, m_dictationClaims + (claim ? 1 : -1));
    if (was != dictation())
        emit dictationChanged();
}

bool Voice::validLanguage(const QString &language) {
    static const QRegularExpression expression("^(auto|[a-z]{2,3}(-[A-Z]{2})?(,[a-z]{2,3})*)$");
    return expression.match(language).hasMatch();
}

void Voice::setLanguage(const QString &language) {
    if (!validLanguage(language) || m_changingLanguage || !ready() || m_language.isEmpty() || language == m_language)
        return;
    if (m_englishModel) {
        emit modelRequested(language);
        return;
    }
    m_changingLanguage = true;
    emit readinessChanged();
    if (m_superwhisper) {
        run({"general", "set", "language", '"' + language + '"'}, 8000, [this](bool, const QString &) {
            m_changingLanguage = false;
            detect();
        });
        return;
    }
    // Couch's own transcriptions read the config each time; Omarchy's
    // dictation service loads it once, so it restarts if it is running.
    run({"config", "set", "whisper.language", language}, 4000, [this](bool, const QString &) {
        QProcess::startDetached("systemctl", {"--user", "try-restart", "voxtype.service"});
        m_changingLanguage = false;
        detect();
    });
}

void Voice::missed() {
    m_powerDeadline.invalidate();
    feedback(tr("Didn't catch that"));
}

void Voice::feedback(const QString &message, const QString &sentence, int duration) {
    m_hide.stop();
    // Time to read what was understood.
    if (!sentence.isEmpty() && duration > 0)
        duration = qMax(duration, 3500);
    m_message = message;
    m_sentence = sentence;
    m_answering = false;
    m_working = false;
    if (!message.isEmpty() && duration > 0)
        m_hide.start(duration);
    emit feedbackChanged();
}

bool Voice::eventFilter(QObject *watched, QEvent *event) {
    const QString keyboard = "keyboard";
    if (event->type() == QEvent::FocusOut) {
        m_confirmKey = false;
        release(keyboard, true);
    }
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
        return false;
    auto *key = static_cast<QKeyEvent *>(event);
    // A remote's microphone key. Qt has no name for it, so it goes by its
    // XKB one, XF86VoiceCommand.
    if (key->nativeVirtualKey() == 0x10081246) {
        if (event->type() == QEvent::KeyPress && !key->isAutoRepeat())
            toggle("remote");
        return true;
    }
    if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter || key->key() == Qt::Key_Select)
        && (key->modifiers() == Qt::NoModifier || key->modifiers() == Qt::KeypadModifier)) {
        if (event->type() == QEvent::KeyRelease && m_confirmKey) {
            if (!key->isAutoRepeat())
                m_confirmKey = false;
            return true;
        }
        if (event->type() == QEvent::KeyPress) {
            if (!key->isAutoRepeat())
                m_confirmKey = accept();
            if (m_confirmKey)
                return true;
        }
    }
    if (key->key() != Qt::Key_V)
        return false;
    if (event->type() == QEvent::KeyRelease) {
        if (m_source != keyboard)
            return false;
        if (!key->isAutoRepeat())
            release(keyboard);
        return true;
    }
    if (!watched->property("voiceKeyEnabled").toBool() || key->modifiers() != Qt::NoModifier)
        return false;
    if (!key->isAutoRepeat())
        hold(keyboard);
    return true;
}

void Voice::hold(const QString &source) {
    if (!m_source.isEmpty() || m_recording || m_transcribing)
        return;
    m_source = source;
    m_question.clear();
    emit interrupted();
    if (!ready()) {
        m_powerDeadline.invalidate();
        m_settingsDeadline.start();
        feedback(tr("Voice isn't set up: Settings > Voice"), {}, 4000);
        detect();
        return;
    }

    m_settingsDeadline.invalidate();
    if (m_microphoneOn && !m_microphoneOn()) {
        m_powerDeadline.invalidate();
        m_microphoneDeadline.start();
        feedback(tr("The microphone is off. Confirm to turn it on"), {}, 4000);
        return;
    }
    m_microphoneDeadline.invalidate();
    const QString runtime = qEnvironmentVariable("COUCH_RUNTIME_DIR", qEnvironmentVariable("XDG_RUNTIME_DIR"));
    if (runtime.isEmpty()) {
        missed();
        return;
    }
    const QString path = runtime + "/couch-voice.wav";
    // This instance owns the runtime socket. Clear any WAV left by a crash
    // and create the replacement with owner-only permissions before recording.
    QFile::remove(path);
    const int fd = ::open(QFile::encodeName(path).constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        missed();
        return;
    }
    ::close(fd);
    m_path = path;
    m_sampleOffset = 0;
    m_level = 0;
    m_levels.clear();
    emit levelsChanged();
    m_stopping = m_discard = m_handsFree = false;
    m_dictating = dictation();
    m_held.start();
    m_cap.start(15000);
    m_meter.start();

    auto *process = m_recording = new QProcess(this);
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::started, this, [this, process] {
        if (m_stopping)
            ::kill(process->processId(), SIGINT);
    });
    // pw-record ends with status 1 when stopped with SIGINT, recording or
    // not, so what tells is the file: at least a tenth of a second of sound
    // past the WAV header, since Superwhisper calls less an error.
    connect(process, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        recordingFinished(m_stopping && QFileInfo(m_path).size() > 44 + 3200);
    });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            recordingFinished(false);
    });
    // Never outlive Couch: a crash mid-recording must not leave the
    // microphone recording.
    process->setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
    process->start("pw-record", {"--rate", "16000", "--channels", "1", "--format", "s16", m_path});
    feedback(m_dictating ? tr("Dictating…") : tr("Listening…"), {}, 0);
}

void Voice::release(const QString &source, bool cancel) {
    if (source != m_source)
        return;
    m_source.clear();
    if (m_recording && !m_stopping)
        stopRecording(cancel || m_held.elapsed() < 300);
}

void Voice::toggle(const QString &source) {
    if (m_recording) {
        if (m_handsFree && !m_stopping && m_held.elapsed() >= 300)
            stopRecording(false);
        return;
    }
    if (!m_source.isEmpty() || m_transcribing)
        return;
    hold(source);
    m_source.clear();
    m_handsFree = m_recording != nullptr;
    m_speech = {};
}

void Voice::stopRecording(bool discard) {
    m_stopping = true;
    m_discard = discard;
    m_meter.stop();
    m_cap.stop();
    m_level = 0;
    if (m_recording->state() == QProcess::Running)
        ::kill(m_recording->processId(), SIGINT);
    auto *process = m_recording;
    QTimer::singleShot(2000, process, [process] {
        if (process->state() != QProcess::NotRunning)
            process->kill();
    });
    if (discard) {
        const auto remaining = m_powerDeadline.isValid() ? m_patience - m_powerDeadline.elapsed() : 0;
        if (remaining > 0)
            feedback(m_confirmationMessage, m_confirmationSentence, int(remaining));
        else
            feedback({});
    } else {
        feedback(tr("Thinking…"), {}, 0);
    }
}

void Voice::recordingFinished(bool ok) {
    m_recording->deleteLater();
    m_recording = nullptr;
    m_cap.stop();
    m_meter.stop();
    m_level = 0;
    if (!ok || m_discard || !ready()) {
        removeRecording();
        if (!m_discard)
            missed();
        return;
    }
    m_transcribing = true;
    if (m_superwhisper) {
        // Its mode is the whole desktop's, so it can change behind Couch's
        // back: asked again right before the recording is handed over.
        runChecked({"models", "show"}, 8000, [this](CommandResult result, const QString &models) {
            if (result == CommandResult::Ok && superwhisperAllowed(superwhisperMode(models), m_cloud))
                transcribe({"transcribe", m_path});
            else
                transcriptionFinished(result == CommandResult::Ok ? CommandResult::Failed : result, {});
        });
        return;
    }
    // Read the active engine in case it changed during recording, and pin it
    // so Voxtype cannot switch to a cloud backend between commands.
    runChecked({"config", "get", "engine"}, 4000, [this](CommandResult result, const QString &output) {
        const auto engine = output.trimmed();
        if (result != CommandResult::Ok || !localEngine(engine))
            transcriptionFinished(result == CommandResult::Ok ? CommandResult::Failed : result, {});
        else
            transcribe({"transcribe", m_path, "--engine", engine});
    });
}

void Voice::transcribe(const QStringList &arguments) {
    runChecked(arguments, 60000, [this](CommandResult result, const QString &output) {
        if (m_superwhisper && result == CommandResult::Ok) {
            m_waiting.start();
            awaitWords(superwhisperSession(output));
            return;
        }
        transcriptionFinished(result, output);
    });
}

void Voice::awaitWords(int session) {
    if (session <= 0) {
        transcriptionFinished(CommandResult::Failed, {});
        return;
    }
    runChecked({"read"}, 5000, [this, session](CommandResult, const QString &output) {
        // While it works, `read` has nothing yet, or the sentence before.
        const auto heard = superwhisperHeard(output, session);
        if (heard.ready)
            transcriptionFinished(heard.failed ? CommandResult::Failed : CommandResult::Ok, heard.text);
        else if (m_waiting.elapsed() > 30000)
            transcriptionFinished(CommandResult::TimedOut, {});
        else
            QTimer::singleShot(120, this, [this, session] { awaitWords(session); });
    });
}

void Voice::transcriptionFinished(CommandResult result, const QString &output) {
    removeRecording();
    m_transcribing = false;
    if (result != CommandResult::Ok) {
        if (result == CommandResult::TimedOut)
            feedback(tr("Speech transcription timed out"));
        else if (result == CommandResult::Unavailable)
            feedback(tr("%1 is unavailable").arg(m_superwhisper ? "Superwhisper" : "Voxtype"));
        else
            feedback(tr("Speech transcription failed"));
        detect();
        return;
    }
    const QString text = m_superwhisper ? output.simplified() : transcript(output);
    if (text.isEmpty()) {
        missed();
    } else if (m_dictating) {
        const QString words = dictationText(text);
        emit dictated(words);
        feedback(tr("Typed"), words);
    } else {
        interpret(text, true);
    }
}

void Voice::removeRecording() {
    if (!m_path.isEmpty())
        QFile::remove(m_path);
    m_path.clear();
}

void Voice::sampleLevel() {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    if (!m_sampleOffset) {
        // Skip WAV chunks before PCM, including libsndfile's optional metadata.
        const QByteArray header = file.read(512);
        for (qsizetype at = 12; at + 8 <= header.size();) {
            if (header.mid(at, 4) == "data") {
                m_sampleOffset = at + 8;
                break;
            }
            const quint32 length = qFromLittleEndian<quint32>(header.constData() + at + 4);
            at += 8 + qint64(length) + (length % 2);
        }
    }
    int peak = 0;
    const qint64 end = file.size() & ~qint64(1);
    if (m_sampleOffset && end > m_sampleOffset && file.seek(qMax(m_sampleOffset, end - 1280))) {
        const auto bytes = file.read(end - file.pos());
        m_sampleOffset = end;
        for (qsizetype i = 0; i + 1 < bytes.size(); i += 2)
            peak = qMax(peak, qAbs(int(qFromLittleEndian<qint16>(bytes.constData() + i))));
    }
    // A soft curve, so a normal voice fills the waves without shouting.
    const qreal now = std::sqrt(qMin(1.0, peak / 16384.0));
    m_level = qMax(m_level * 0.65, now);
    m_levels.append(now);
    while (m_levels.size() > 32)
        m_levels.removeFirst();
    emit feedbackChanged();
    emit levelsChanged();
    // Couch's own sound at the start is not the user speaking.
    if (!m_handsFree || m_held.elapsed() < m_chime)
        return;
    const auto state = m_speech.feed(now, m_held.elapsed());
    if (state == SpeechEnd::Finished) {
        stopRecording(false);
    } else if (state == SpeechEnd::Silent) {
        stopRecording(true);
        feedback(tr("I didn't hear anything"));
    }
}

QString Voice::transcript(const QString &output) {
    static const QRegularExpression progress(
        R"(^(?:Loading audio file:.*|Audio format:.*|Processing [0-9]+ samples.*|\d{4}-\d\d-\d\dT\S+\s+(?:TRACE|DEBUG|INFO|WARN|ERROR)\b.*)$)");
    static const QRegularExpression ansi(R"(\x1b\[[0-9;]*m)");
    QStringList lines;
    for (const auto &line : output.split('\n')) {
        const QString text = QString(line).remove(ansi).trimmed();
        if (!text.isEmpty() && !progress.match(text).hasMatch())
            lines << text;
    }
    return lines.join(' ').simplified();
}

int Voice::superwhisperSession(const QString &output) {
    return QJsonDocument::fromJson(output.toUtf8()).object().value("session_id").toInt();
}

Voice::Heard Voice::superwhisperHeard(const QString &output, int session) {
    const auto last = QJsonDocument::fromJson(output.toUtf8()).object();
    if (last.value("session_id").toInt() != session)
        return {};
    const QString text = last.value("text").toString().simplified();
    return {true, last.contains("error") && !last.value("error").isNull(),
            text.isEmpty() ? last.value("raw").toString().simplified() : text};
}

QStringList Voice::superwhisperLanguages(const QString &general) {
    QStringList codes;
    for (const auto &value : QJsonDocument::fromJson(general.toUtf8()).object()
                                 .value("options").toObject().value("languages").toArray())
        codes << value.toObject().value("value").toString();
    codes.removeAll(QString());
    return codes;
}

QStringList Voice::whisperLanguages() {
    static const QStringList codes = QString("auto af am ar as az ba be bg bn bo br bs ca cs cy da de el en es et eu fa fi fo fr gl gu ha haw he hi hr ht hu hy id is it ja jw ka kk km kn ko la lb ln lo lt lv mg mi mk ml mn mr ms mt my ne nl nn no oc pa pl ps pt ro ru sa sd si sk sl sn so sq sr su sv sw ta te tg th tk tl tr tt uk ur uz vi yi yo yue zh").split(' ');
    return codes;
}

QString Voice::superwhisperMode(const QString &models) {
    return QJsonDocument::fromJson(models.toUtf8()).object().value("processing").toString();
}

QString Voice::superwhisperLocalMode(const QString &models) {
    QString best;
    for (const auto &value : QJsonDocument::fromJson(models.toUtf8()).object().value("processingModes").toArray()) {
        const auto mode = value.toObject();
        const QString name = mode.value("value").toString();
        if (!name.startsWith("offline") || !mode.value("missing").isArray() || !mode.value("missing").toArray().isEmpty())
            continue;
        if (best.isEmpty() || name == "offline")
            best = name;
    }
    return best;
}

bool Voice::superwhisperAllowed(const QString &mode, bool cloud) {
    return mode == "offline" || mode == "offline_lite" || (cloud && mode == "cloud");
}

QByteArray Voice::setupScript(const QString &task) {
    // Omarchy's installers also make the program the desktop's dictation;
    // what the user dictates with is not Couch's to change.
    static const QByteArray install = R"(
before=$(omarchy-default-dictation 2>/dev/null) || before=
# In the background it does not end by opening Superwhisper's settings, a
# window with no way back for who has a remote.
quiet=
script=$(command -v omarchy-install-dictation-ENGINE)
grep -qs -- --background "$script" && quiet=--background
# Voxtype's asks in a terminal before it installs; already there, it does not.
[[ ENGINE == voxtype ]] && { omarchy-pkg-add wtype voxtype-bin || exit; }
omarchy-install-dictation-ENGINE $quiet || exit
if [[ -n $before && $before != ENGINE ]]; then
  omarchy-dictation-use "$before" && omarchy-restart-hyprctl
fi
)";
    // The smaller of the two on-device modes: commands are short, and it
    // knows 25 European languages. It says only names and percentages, so
    // there is nothing to translate.
    static const QByteArray local = R"(
mode=offline_lite
missing() { superwhisper models show | jq -r --arg mode "$mode" '.processingModes[] | select(.value == $mode) | .missing[]'; }
wanted=$(missing) || exit
for model in $wanted; do superwhisper models download "$model" >/dev/null || exit; done
still=0
while left=$(missing) && [[ -n $left ]]; do
  now=$(superwhisper models show | jq -r --arg left "$left" '.models[] | select(.id as $id | $left | split("\n") | index($id))
    | "\(.title)  \(if .sizeBytes > 0 then 100 * .partialBytes / .sizeBytes | floor else 0 end)%"' | paste -sd '|' | sed 's/|/  ·  /g')
  printf '\r\033[K%s' "$now"
  if [[ $now == "${last:-}" ]]; then still=$((still + 1)); else still=0; fi
  last=$now
  # Two minutes without a byte: it is not going to finish.
  if (( still > 60 )); then echo; superwhisper models show | jq '[.models[].download]'; exit 1; fi
  sleep 2
done
echo
superwhisper models select "$mode" >/dev/null
)";
    if (task == "voxtype" || task == "superwhisper")
        return QByteArray(install).replace("ENGINE", task.toUtf8());
    return task == "superwhisper-local" ? local : QByteArray();
}

QString Voice::dictationText(const QString &transcript) {
    // Whisper ends every phrase with a full stop, which is wrong in a search
    // box or a name. Keep it only when there is more than one sentence.
    static const QRegularExpression sentences(R"([.!?…]\s)");
    QString text = transcript.simplified();
    if (text.endsWith('.') && !text.endsWith("..") && !sentences.match(text).hasMatch())
        text.chop(1);
    return text;
}

void Voice::submit(const QString &sentence) {
    interpret(sentence, false);
}

void Voice::interpret(const QString &sentence, bool spoken) {
    if (m_answerScope)
        m_answerScope(true);
    // A command from the assistant shows with the words that led to it.
    act(sentence, spoken, m_obeying && !m_question.isEmpty() ? m_question : sentence);
    if (m_answerScope)
        m_answerScope(false);
}

void Voice::act(const QString &command, bool spoken, const QString &sentence) {
    const auto result = Intents::parse(command, m_obeying);
    if (!m_obeying && !powerWaits() && m_choose && m_choose(result, command, sentence))
        return;
    if (result.action == Intents::Yes && spoken && powerWaits()) {
        confirm();
        return;
    }
    const bool waited = powerWaits();
    m_powerDeadline.invalidate();
    m_settingsDeadline.invalidate();
    QString prompt;
    switch (result.action) {
    case Intents::Shutdown: prompt = tr("Say yes to shut down"); break;
    case Intents::Restart: prompt = tr("Say yes to restart"); break;
    case Intents::Sleep: prompt = tr("Say yes to sleep"); break;
    case Intents::No:
        if (waited) {
            conclude(tr("Canceled"), sentence, false);
            return;
        }
        Q_FALLTHROUGH();
    // With nothing waiting, a yes or a no answers the assistant.
    case Intents::Yes:
    case Intents::Unknown:
        if (m_assistant && !m_obeying) {
            ask(sentence);
            return;
        }
        conclude(tr("Sorry, I didn't get that"), sentence); return;
    default: emit actionRequested(result.action, result.argument, sentence); return;
    }
    m_pendingPower = result.action;
    m_proposed = false;
    m_patience = 5000;
    m_confirmationSentence = sentence;
    m_powerDeadline.start();
    m_confirmationMessage = prompt + " · " + tr("Confirm to continue");
    feedback(m_confirmationMessage, sentence, 5000);
    emit said(prompt);
}

void Voice::propose(const QString &question) {
    m_proposed = true;
    // Longer than a power action: there is a question to hear first.
    m_patience = 15000;
    m_confirmationSentence = m_question;
    // In the language of the question.
    if (m_answerScope)
        m_answerScope(true);
    m_confirmationMessage = question + " · " + tr("Say yes, or press OK");
    if (m_answerScope)
        m_answerScope(false);
    m_powerDeadline.start();
    feedback(m_confirmationMessage, m_question, m_patience);
    emit said(question);
}

void Voice::conclude(const QString &message, const QString &sentence, bool aloud) {
    feedback(message, sentence);
    if (aloud)
        emit said(message);
}

void Voice::ask(const QString &sentence) {
    m_question = sentence;
    feedback(tr("Thinking…"), sentence, 0);
    emit asked(sentence);
}

void Voice::progress(const QString &message) {
    if (m_question.isEmpty())
        return;
    feedback(message, m_question, 0);
    m_working = true;
    emit feedbackChanged();
}

void Voice::answered(const QString &text) {
    if (m_recording || m_transcribing)
        return; // the user has moved on
    // As long as it takes to read, or to hear.
    feedback(text, m_question, 3500 + 75 * int(text.size()));
    m_answering = true;
    m_question.clear();
    emit feedbackChanged();
    emit said(text);
}

void Voice::obey(const QString &command) {
    if (m_recording || m_transcribing)
        return;
    // Never as something the user said: a "yes" to shutting down is theirs.
    m_obeying = true;
    interpret(command, false);
    m_obeying = false;
}

bool Voice::confirmationPending() const {
    return !m_message.isEmpty()
        && ((m_message == m_confirmationMessage && powerWaits())
            || (m_microphoneDeadline.isValid() && m_microphoneDeadline.elapsed() < 4000)
            || (m_settingsDeadline.isValid() && m_settingsDeadline.elapsed() < 4000));
}

void Voice::microphoneResult(bool on) {
    feedback(on ? tr("Microphone on: hold again and speak") : tr("Could not turn on a microphone"), {}, 2500);
}

bool Voice::accept() {
    if (!confirmationPending())
        return false;
    if (m_message == m_confirmationMessage && powerWaits()) {
        confirm();
        return true;
    }
    if (m_microphoneDeadline.isValid() && m_microphoneDeadline.elapsed() < 4000) {
        m_microphoneDeadline.invalidate();
        feedback({});
        emit microphoneRequested();
        return true;
    }
    if (m_settingsDeadline.isValid() && m_settingsDeadline.elapsed() < 4000) {
        m_settingsDeadline.invalidate();
        feedback({});
        emit settingsRequested();
        return true;
    }
    return false;
}

void Voice::confirm() {
    m_powerDeadline.invalidate();
    emit feedbackChanged();
    if (m_recording && !m_stopping)
        stopRecording(true);
    if (m_proposed)
        emit confirmed(m_confirmationSentence);
    else
        emit actionRequested(m_pendingPower, {}, m_confirmationSentence);
}
