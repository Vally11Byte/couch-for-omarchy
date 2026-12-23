#include "rows.h"
#include "filebrowser.h"
#include "watching/watching.h"
// couch — a home screen for a TV box: big tiles, a controller, full screen apps.

#include <QSet>
#include <QFile>
#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QKeyEvent>
#include <QLockFile>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QThread>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QtQml>
#include <QQuickItem>
#include <QQuickStyle>
#include <QProcess>
#include <QPointer>
#include <QQuickWindow>
#include <QScreen>
#include <QTextStream>
#include <QTimer>
#include <QUrl>

#include <LayerShellQt/Window>

#include "backend.h"
#include "drives.h"
#include "gamepad.h"
#include "icons.h"
#include "session.h"
#include "system.h"
#include "tv/tvcontrol.h"
#include "theme.h"
#include "translator.h"
#include "typer.h"
#include "updater.h"
#include "voice.h"
#include "sounds.h"
#include "speaker.h"
#include "assistant.h"
#include "controls.h"
#include "skills.h"

#include <unistd.h>

namespace {
// Qt Quick's shortcuts say when a key goes down, never when it comes up. The
// home needs both for Enter and Space, which open a tile when let go and its
// menu when held; the controller's A says so itself.
class AcceptKeys : public QObject {
public:
    AcceptKeys(Gamepad *gamepad, QObject *parent) : QObject(parent), m_gamepad(gamepad) {}
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::KeyPress)
            m_gamepad->setInUse(false);
        if (event->type() == QEvent::KeyRelease) {
            const auto *key = static_cast<QKeyEvent *>(event);
            if (!key->isAutoRepeat() && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter
                                        || key->key() == Qt::Key_Select || key->key() == Qt::Key_Space))
                emit m_gamepad->acceptReleased();
        }
        return false;
    }

private:
    Gamepad *m_gamepad;
};

// While the TV shows one of its own apps Couch still has this PC's remote: its
// keys go on to the TV, instead of moving about a home nobody sees. Home and
// Esc stay Couch's, and bring the PC back.
class TvKeys : public QObject {
public:
    TvKeys(TvControl *tv, QObject *parent) : QObject(parent), m_tv(tv) {}
    bool eventFilter(QObject *, QEvent *event) override {
        const auto type = event->type();
        if ((type != QEvent::KeyPress && type != QEvent::ShortcutOverride) || !m_tv->tvAppShown())
            return false;
        const auto *key = static_cast<QKeyEvent *>(event);
        const QString name = TvControl::keyName(key->key(), key->nativeVirtualKey());
        if (name.isEmpty() || (key->modifiers() & ~Qt::KeypadModifier))
            return false;
        event->accept(); // so none of Couch's shortcuts takes it
        // Held, a key repeats faster than a TV follows over the network.
        if (type == QEvent::KeyPress && (!key->isAutoRepeat() || !m_last.isValid() || m_last.elapsed() >= 180)) {
            m_last.start();
            m_tv->sendKey(name);
        }
        return true;
    }

private:
    TvControl *m_tv;
    QElapsedTimer m_last;
};

int cliMessage(int argc, char *argv[], int status, const char *message, const QString &argument = {}) {
    QCoreApplication app(argc, argv);
    Translator translator;
    app.installTranslator(&translator);
    const QString text = QCoreApplication::translate("CLI", message);
    QTextStream(status ? stderr : stdout) << (argument.isEmpty() ? text : text.arg(argument)) << '\n';
    return status;
}
}

int main(int argc, char *argv[]) {
    // sudo asking for a password, in a job of the Couch on screen.
    if (qEnvironmentVariableIsSet(Jobs::socketVariable)) {
        QCoreApplication app(argc, argv);
        return Jobs::askPass(qEnvironmentVariable(Jobs::socketVariable));
    }
    // `couch` and `couch tv` show the TV; `couch desktop` leaves it;
    // `couch panel` is the return combo from the keyboard (the panel over
    // an app, or the TV). When a
    // Couch is already running, the request goes to it and this one exits,
    // which makes `couch` the command to bind to a key.
    QString request = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString("tv");
    if (request == "--help" || request == "-h")
        return cliMessage(argc, argv, 0, QT_TRANSLATE_NOOP("CLI", "Usage: couch [tv|desktop|panel|voice start|voice stop|voice toggle] | couch do <sentence>"));
    const bool sentenceRequest = request == "do";
    if (sentenceRequest) {
        QStringList words;
        for (int i = 2; i < argc; ++i)
            words << QString::fromLocal8Bit(argv[i]);
        const QString sentence = words.join(' ').simplified();
        if (sentence.isEmpty() || sentence.toUtf8().size() > 8188)
            return cliMessage(argc, argv, 1, QT_TRANSLATE_NOOP("CLI", "Usage: couch do <sentence>"));
        request += ' ' + sentence;
    } else if (request == "voice" && argc > 2 && (QByteArray(argv[2]) == "start" || QByteArray(argv[2]) == "stop" || QByteArray(argv[2]) == "toggle")) {
        // `couch voice start` / `stop`: push to talk from a held Hyprland
        // binding (o.bind_hold), since inside an app Couch has no keyboard.
        // `toggle` is one press, for a remote's microphone key.
        request += ' ' + QString::fromLocal8Bit(argv[2]);
    } else if (request != "tv" && request != "desktop" && request != "panel") {
        return cliMessage(argc, argv, 1, QT_TRANSLATE_NOOP("CLI", "couch: unknown command '%1' (try --help)"), request);
    }
    // Acquire ownership before starting anything that can read the pad.
    QLockFile instance(Backend::instanceLockPath());
    instance.setStaleLockTime(0);
    QElapsedTimer startup;
    startup.start();
    while (!instance.tryLock()) {
        if (Backend::sendToRunning(request))
            return 0;
        if (instance.error() != QLockFile::LockFailedError || startup.elapsed() >= 5000)
            return cliMessage(argc, argv, 1, QT_TRANSLATE_NOOP("CLI", "Could not contact the running Couch instance"));
        QThread::msleep(50);
    }
    if (Backend::sendToRunning(request))
        return 0;
    if (sentenceRequest || request.startsWith("voice "))
        return cliMessage(argc, argv, 1, QT_TRANSLATE_NOOP("CLI", "Couch is not running"));

    QGuiApplication app(argc, argv);
    app.setApplicationName("couch");
    app.setApplicationVersion("0.1.0");

    // Matches the window to couch.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon.
    app.setDesktopFileName("couch");
    app.setWindowIcon(QIcon::fromTheme("couch"));

    QQuickStyle::setStyle("Material");
    // A see-through window, so Omarchy's Glassy mode can show the blurred
    // desktop behind the TV.
    QQuickWindow::setDefaultAlphaBuffer(true);

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;
    Gamepad gamepad;
    System system;
    QObject::connect(&system, &System::operationFailed, &backend, &Backend::operationFailed);
    Typer typer;
    Voice voice;
    Speaker speaker;
    Assistant assistant;
    // What the assistant does in Couch beyond the voice commands. The items
    // come further down, once all they act on exists.
    Controls controls;
    Updater updater;
    QObject::connect(&updater, &Updater::failed, &backend, &Backend::operationFailed);
    QObject::connect(&updater, &Updater::needsTerminal, &backend, &Backend::openCouchInstall);
    QObject::connect(&backend, &Backend::terminalTaskClosed, &voice, [&](const QString &task) {
        if (task == "couch-install")
            updater.installFinished();
        else if (task == "omarchy-update")
            system.recheckUpdates();
        else if (task == "voice-setup" || task == "voxtype-language")
            voice.detect();
        // Heard at once, a new voice says it is there.
        if (task == "voice-setup") {
            const bool before = speaker.ready();
            speaker.refresh();
            if (!before && speaker.ready())
                speaker.sample();
        }
    });
    auto configureVoice = [&] { voice.configure(backend.voiceEngine(), backend.voiceCloud()); };
    configureVoice();
    QObject::connect(&backend, &Backend::tilesChanged, &voice, configureVoice);
    translator.setOverride(backend.appLanguage());
    QObject::connect(&backend, &Backend::tilesChanged, &translator, [&] { translator.setOverride(backend.appLanguage()); });
    // The language picked at the first run, given to speech recognition once
    // it works. Once only: a change that needs a download asks no more.
    auto giveSpeechLanguage = [&] {
        const QString wanted = backend.speechLanguage();
        if (wanted.isEmpty() || !voice.ready() || voice.changingLanguage() || voice.language().isEmpty())
            return;
        backend.setSpeechLanguage({});
        if (voice.language() != wanted && voice.languages().contains(wanted))
            voice.setLanguage(wanted);
    };
    QObject::connect(&voice, &Voice::readinessChanged, &backend, giveSpeechLanguage);
    QObject::connect(&backend, &Backend::tilesChanged, &voice, giveSpeechLanguage);
    auto configureAssistant = [&] {
        const auto &settings = backend.settings();
        // The voice speaks what the user speaks, which may not be the
        // language of the interface.
        const QString heard = voice.language().section(',', 0, 0).section('-', 0, 0);
        speaker.setLanguage(heard.isEmpty() || heard == "auto" ? translator.language() : heard);
        Intents::setLanguages(Intents::languagesFor(heard, translator.language()));
        speaker.configure(settings.speakAnswers, settings.speakVoice, settings.speakSpeed);
        const auto model = settings.aiModels.value(settings.aiModel);
        assistant.configure(model.url, model.token, model.model);
        const bool reads = settings.speakAnswers && speaker.ready();
        translator.setSpokenLanguage(reads ? speaker.voice().section('_', 0, 0) : QString());
        assistant.setManner({settings.conciseAnswers, reads ? QLocale::languageToString(QLocale(speaker.voice().left(5)).language()) : QString()});
        voice.setAssistant(assistant.ready());
        assistant.lookup()->configure(settings.searchUrl, heard == "auto" ? QString() : heard);
        if (settings.aiScreen)
            assistant.setScreen([&backend](Assistant::Picture done) { backend.captureScreen(std::move(done)); });
        else
            assistant.setScreen({});
    };
    configureAssistant();
    voice.setAnswerScope([&translator](bool on) { translator.speaking(on); });
    QObject::connect(&voice, &Voice::readinessChanged, &assistant, configureAssistant);
    QObject::connect(&backend, &Backend::tilesChanged, &assistant, configureAssistant);
    QObject::connect(&translator, &Translator::changed, &assistant, configureAssistant);
    QObject::connect(&voice, &Voice::said, &speaker, &Speaker::say);
    speaker.setAnswerScope([&](bool on) {
        if (on)
            configureAssistant(); // the voice may just have been picked
        translator.speaking(on);
    });
    QObject::connect(&voice, &Voice::interrupted, &speaker, &Speaker::stop);
    QObject::connect(&voice, &Voice::interrupted, &assistant, &Assistant::cancel);
    Sounds sounds;
    int questions = 0;
    std::function<QStringList()> watched;
    // Set once the servers are there, further down.
    std::function<void(const QString &, std::function<void(const QString &, const QList<Offer> &)>)> watch;
    std::function<QString(const QString &)> resumed; // goes on with something left halfway, and names it
    std::function<QString(const QString &)> genreNamed;
    QObject::connect(&voice, &Voice::interrupted, &assistant, [&questions] { ++questions; });
    QObject::connect(&assistant, &Assistant::progress, &voice, &Voice::progress);
    QObject::connect(&assistant, &Assistant::pictureRefused, &backend, [&backend] { backend.setAiScreen(false); });
    QObject::connect(&voice, &Voice::asked, &assistant, [&](const QString &sentence) {
        // The voice may have been downloaded since.
        configureAssistant();
        if (!backend.aiScene()) {
            assistant.setScene({});
            assistant.ask(sentence);
            return;
        }
        // Spoken over meanwhile, the question is dropped.
        backend.scene([&, sentence, question = questions](Assistant::Scene scene) {
            if (question != questions)
                return;
            assistant.setScene(Assistant::describe(scene));
            assistant.ask(sentence);
        });
    });
    QObject::connect(&assistant, &Assistant::answered, &voice, &Voice::answered);
    // The sounds: what the buttons do is told by the screens themselves.
    auto styleSounds = [&, style = QString()]() mutable {
        const QString now = backend.sounds();
        if (now == style)
            return;
        const bool changed = !style.isEmpty();
        sounds.setStyle(style = now);
        voice.setChime(now == "off" ? 0 : Sounds::milliseconds(now, Sounds::Listen) + 120);
        if (changed)
            sounds.play(Sounds::Open); // the new one, to hear it
    };
    styleSounds();
    QObject::connect(&backend, &Backend::tilesChanged, &sounds, styleSounds);
    QObject::connect(&voice, &Voice::feedbackChanged, &sounds, [&, listened = false, asked = false]() mutable {
        if (const bool listens = voice.listening(); listens != listened) {
            listened = listens;
            sounds.play(listens ? Sounds::Listen : Sounds::Heard);
        }
        if (const bool asks = voice.confirmationPending(); asks != asked) {
            asked = asks;
            if (asks)
                sounds.play(Sounds::Question);
        }
    });
    QObject::connect(&assistant, &Assistant::pageOpened, &sounds, [&] {
        if (assistant.choosing())
            sounds.play(Sounds::Question);
    });
    QObject::connect(backend.jobs(), &Jobs::askingChanged, &sounds, [&] {
        if (backend.jobs()->asking())
            sounds.play(backend.jobs()->wrong() ? Sounds::Error : Sounds::Question);
    });
    const auto wentWrong = [&] { sounds.play(Sounds::Error); };
    QObject::connect(&backend, &Backend::launchFailed, &sounds, wentWrong);
    QObject::connect(&backend, &Backend::launchError, &sounds, wentWrong);
    QObject::connect(&backend, &Backend::launchTimedOut, &sounds, wentWrong);
    QObject::connect(&backend, &Backend::operationFailed, &sounds, wentWrong);
    // "Which one?": asked on the assistant's page, with a model or without.
    QObject::connect(&backend, &Backend::choicesOffered, &assistant, &Assistant::offer);
    QObject::connect(&backend, &Backend::somethingOpened, &assistant, &Assistant::dropChoices);
    voice.setChooser([&](const Intents::Result &result, const QString &command, const QString &sentence) {
        if (result.action == Intents::Home)
            assistant.dropChoices();
        QString outcome;
        if (!assistant.choose(result, command, &outcome))
            return false;
        voice.conclude(outcome, sentence, !backend.conciseAnswers());
        return true;
    });
    Controls::Plan waiting;
    auto planned = [&](const QStringList &commands) {
        translator.speaking(true);
        const auto plan = controls.plan(commands);
        translator.speaking(false);
        return plan;
    };
    assistant.setCheck([&](const QStringList &commands) {
        const auto plan = planned(commands);
        if (plan.known)
            return plan.problem;
        return Intents::parse(commands.first(), true).action == Intents::Unknown ? QString("There is no such command.") : QString();
    });
    QObject::connect(&assistant, &Assistant::commanded, &voice, [&](const QStringList &commands) {
        const auto plan = planned(commands);
        if (!plan.known) {
            voice.obey(commands.first());
        } else if (plan.asks) {
            waiting = plan;
            voice.propose(plan.question);
        } else {
            // Said first: what is done may close the card, or Couch.
            voice.conclude(plan.done, voice.question(), !backend.conciseAnswers());
            plan.run();
        }
    });
    QObject::connect(&voice, &Voice::confirmed, &backend, [&](const QString &sentence) {
        const auto plan = std::exchange(waiting, {});
        voice.conclude(plan.done, sentence, !backend.conciseAnswers());
        plan.run();
    });
    // A screen of Couch's own, over an app, brings Couch forward.
    QObject::connect(&controls, &Controls::screenRequested, &backend, &Backend::showTv);
    QObject::connect(&assistant, &Assistant::failed, &voice, [&voice](const QString &message) { voice.conclude(message); });
    // The page is Couch's: over an app, Couch comes forward to show it.
    QObject::connect(&assistant, &Assistant::pageOpened, &backend, &Backend::showTv);
    QObject::connect(&assistant, &Assistant::openRequested, &backend, [&backend](const QUrl &url) { backend.openAddress(url.toString()); });
    QObject::connect(&assistant, &Assistant::editRequested, &backend, [&](const QString &path) {
        backend.editText(path, Assistant::tr("Instructions"));
    });
    QObject::connect(&backend, &Backend::voiceSentenceReceived, &voice, &Voice::submit);
    QObject::connect(&voice, &Voice::settingsRequested, &backend, &Backend::showTv);
    QObject::connect(&voice, &Voice::actionRequested, &backend,
                     [&](Intents::Action action, const QString &argument, const QString &sentence) {
        // Nothing on the home has that name: a film or series may, and then
        // it is for the assistant.
        const auto otherwise = [&, sentence] {
            // "Play me something relaxing": no app's name, but a sentence.
            if (assistant.ready() && !voice.obeying())
                voice.ask(sentence);
            else
                voice.conclude(Voice::tr("Sorry, I didn't get that"), sentence);
        };
        const auto fromLibrary = [&, argument, sentence, otherwise] {
            // Spoken over meanwhile, the answer is dropped.
            watch(argument, [&, argument, sentence, otherwise, question = questions](const QString &title, const QList<Offer> &choices) {
                if (question != questions)
                    return;
                if (!choices.isEmpty()) {
                    assistant.offer(choices);
                    voice.conclude(Assistant::tr("Which one?"), sentence);
                }
                else if (title.isEmpty()) {
                    // "A horror film": no title, but there are those to show.
                    const QString genre = genreNamed(Intents::title(argument).name);
                    if (genre.isEmpty()) {
                        otherwise();
                        return;
                    }
                    emit controls.screenRequested("search", genre);
                    voice.conclude(Voice::tr("Opening %1").arg(genre), sentence, !backend.conciseAnswers());
                }
                else
                    voice.conclude(Voice::tr("Opening %1").arg(title), sentence, !backend.conciseAnswers());
            });
        };
        if (action == Intents::Resume) {
            if (const QString title = resumed(argument); !title.isEmpty()) {
                voice.conclude(Voice::tr("Opening %1").arg(title), sentence, !backend.conciseAnswers());
                return;
            }
            if (Intents::title(argument).name.isEmpty()) {
                otherwise();
                return;
            }
        }
        // "The film of Minecraft" is not the game.
        const bool opens = action == Intents::Open || action == Intents::Resume;
        if (const auto title = Intents::title(argument); opens && title.library && !title.name.isEmpty()) {
            fromLibrary();
            return;
        }
        const QString outcome = backend.executeVoice(action, argument, system);
        if (outcome.isEmpty()) {
            // "Open the settings", with or without a model.
            if (opens) {
                // In the language spoken, then the interface's.
                QString heard = voice.language().section(',', 0, 0).section('-', 0, 0);
                if (heard.isEmpty() || heard == "auto")
                    heard = speaker.voice().section('_', 0, 0);
                QString screen = controls.screenNamed(argument, [&](const char *text) { return translator.in(heard, text); });
                if (screen.isEmpty())
                    screen = controls.screenNamed(argument, [](const char *text) { return Controls::tr(text); });
                if (!screen.isEmpty()) {
                    const auto plan = planned({"show " + screen});
                    voice.conclude(plan.done, sentence, !backend.conciseAnswers());
                    plan.run();
                    return;
                }
                fromLibrary();
                return;
            }
            otherwise();
            return;
        }
        // Concise: what is heard or seen at once needs no words over it.
        static const QSet<int> plain{Intents::Volume, Intents::Louder, Intents::Quieter, Intents::Mute,
                                     Intents::Unmute, Intents::Pause, Intents::Play};
        voice.conclude(outcome, sentence, !(backend.conciseAnswers() && plain.contains(action)));
    });
    QObject::connect(&gamepad, &Gamepad::buttonChanged, &voice, [&](int button, bool down, const QString &device) {
        if (button != Gamepad::R3)
            return;
        if (down) {
            backend.wake();
            backend.noteInput();
            voice.hold(device);
        } else {
            voice.release(device);
        }
    });
    gamepad.setAcceptHandler([&voice] { return voice.accept(); });
    QObject::connect(&backend, &Backend::voiceHoldRequested, &voice, [&](bool down) {
        if (down) {
            backend.wake();
            backend.noteInput();
            voice.hold("binding");
        } else {
            voice.release("binding");
        }
    });
    QObject::connect(&backend, &Backend::voiceToggleRequested, &voice, [&] {
        backend.wake();
        backend.noteInput();
        voice.toggle("remote");
    });
    // Listening to a muted microphone would only record silence.
    voice.setMicrophoneCheck([&system] { return !system.micMuted() && !system.input().isEmpty(); });
    QObject::connect(&voice, &Voice::microphoneRequested, &system, [&system, &voice] {
        system.enableMicrophone([&voice](bool on) { voice.microphoneResult(on); });
    });
    // COUCH_MEDIA_ROOT: the demo recorder plugs in a stick that is a folder.
    Drives drives(qEnvironmentVariable("COUCH_MEDIA_ROOT"));
    // Starting at login, and the TV back on screen after a sleep.
    Session session;
    QObject::connect(&session, &Session::operationFailed, &backend, &Backend::operationFailed);
    QObject::connect(&session, &Session::sleeping, &backend, &Backend::sleeping);
    // Guide acts like the held return combo unless Steam wants it; `couch
    // panel` (a bound key, a remote's Home key) does too.
    gamepad.setGuideHandler([&backend] { return backend.guideForCouch(); });
    QObject::connect(&backend, &Backend::returnRequested, &gamepad, &Gamepad::returnRequested);
    // The TV, when one can be controlled (CEC adapter or network remote).
    TvControl tv;
    QObject::connect(&tv, &TvControl::operationFailed, &backend, &Backend::operationFailed);
    QObject::connect(&session, &Session::sleeping, &tv, &TvControl::sleeping);
    backend.setBeforeSleep([&tv](std::function<void()> sleep) { tv.offThen(std::move(sleep)); });
    auto holdSleep = [&] { session.setHoldSleep(tv.offOnSleep() && tv.canPowerOff()); };
    QObject::connect(&tv, &TvControl::changed, &session, holdSleep);
    holdSleep();
    if (request != "desktop")
        QTimer::singleShot(0, &tv, &TvControl::sessionStarted);
    // While Couch is on screen the TV shows the PC's input: look which one
    // it is, a moment after Couch comes forward and once after starting.
    QObject::connect(&backend, &Backend::tvShown, &tv, [&tv] {
        QTimer::singleShot(3000, &tv, &TvControl::learnPcInput);
    });
    QTimer::singleShot(15000, &tv, &TvControl::learnPcInput);
    QObject::connect(&backend, &Backend::tvAppRequested, &tv, [&](const QString &id, const QString &name) {
        Q_UNUSED(name)
        tv.launchApp(id);
    });
    app.installEventFilter(new TvKeys(&tv, &app));
    QObject::connect(&backend, &Backend::tvKey, &tv, [&tv](const QString &key) {
        if (key == "volumeup")
            tv.volumeUp();
        else if (key == "volumedown")
            tv.volumeDown();
        else
            tv.mute();
    });
    QObject::connect(&tv, &TvControl::tvAppShownChanged, &backend, [&] { backend.setTvApp(tv.tvAppShown()); });
    QObject::connect(&backend, &Backend::terminalTaskClosed, &tv, [&tv](const QString &task) {
        if (task == "cec-setup")
            tv.cecSetUp();
    });
    // Refresh the compositor geometry and motion settings after config changes.
    QObject::connect(&backend, &Backend::configReloaded, &theme, &Theme::refreshHyprland);

    // The return combo works from inside any app, because Couch reads the
    // controller directly rather than through window focus; Main.qml decides
    // what it does (back to the TV, or the quick panel when the TV is in
    // front). It follows the config file live like the tiles do.
    auto applyCombo = [&] {
        gamepad.setReturnCombo(Gamepad::parseCombo(backend.settings().returnCombo),
                               backend.settings().returnHoldMs);
    };
    applyCombo();
    QObject::connect(&backend, &Backend::tilesChanged, &gamepad, applyCombo);

    // QML names the buttons (Gamepad.Accept) through the type itself.
    qmlRegisterUncreatableType<Gamepad>("Couch", 1, 0, "Gamepad", "use the gamepad context property");

    QQmlApplicationEngine engine;
    // The windows go first on quit: objects made after the engine are
    // destroyed before it, and the screens still bound to them would
    // complain about each one as it went.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &engine, [&engine] {
        const auto windows = engine.rootObjects();
        qDeleteAll(windows);
    });
    engine.addImageProvider("icon", new IconProvider);
    auto *snapshots = new SnapshotProvider;
    engine.addImageProvider("snapshot", snapshots);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("jobs", backend.jobs());
    engine.rootContext()->setContextProperty("updater", &updater);
    engine.rootContext()->setContextProperty("gamepad", &gamepad);
    engine.rootContext()->setContextProperty("system", &system);
    engine.rootContext()->setContextProperty("drives", &drives);
    engine.rootContext()->setContextProperty("typer", &typer);
    engine.rootContext()->setContextProperty("voice", &voice);
    engine.rootContext()->setContextProperty("speaker", &speaker);
    engine.rootContext()->setContextProperty("sounds", &sounds);
    engine.rootContext()->setContextProperty("assistant", &assistant);
    engine.rootContext()->setContextProperty("lookup", assistant.lookup());
    engine.rootContext()->setContextProperty("session", &session);
    engine.rootContext()->setContextProperty("tv", &tv);
    // Register the Home feature objects.
    Rows rows(backend.configPath());
    QObject::connect(&backend, &Backend::tilesChanged, &rows, &Rows::reload);
    engine.rootContext()->setContextProperty("rows", &rows);
    FileBrowser fileBrowser;
    Watching watching(backend.configPath(), [&backend](const QString &name, const QStringList &command) {
        backend.openCommand(name, "play", command);
    });
    QObject::connect(&backend, &Backend::tilesChanged, &watching, &Watching::reload);
    backend.setKodiMedia([&watching](const QString &method, std::function<void(bool)> done) { watching.kodiMedia(method, std::move(done)); });
    engine.rootContext()->setContextProperty("watching", &watching);
    assistant.setInfo([&](const QString &topic) {
        // In the language the user hears, as the names in the commands are.
        translator.speaking(true);
        QString text;
        if (topic == "guide") text = Skills::manual();
        else if (topic == "page") text = Assistant::pageGuide(theme.background().name(), theme.foreground().name(), theme.accent());
        else if (topic == "screens") text = controls.describe(Controls::Screen, backend.aiScene());
        else if (topic == "settings") text = controls.describe(Controls::Setting, backend.aiScene());
        else if (topic == "actions") text = controls.describe(Controls::Action, backend.aiScene());
        else if (topic == "library") {
            if (!backend.aiScene()) {
                text = "The user has not let you know their things (Settings, Voice and assistant, Let it know what you are using).";
            } else {
                QStringList apps, games;
                for (const auto &tile : backend.tiles())
                    apps << tile.toMap().value("name").toString();
                for (const auto &game : backend.games())
                    games << game.toMap().value("name").toString();
                QStringList where;
                for (const auto &entry : watching.items()) {
                    const auto item = entry.toMap();
                    const int left = int((item.value("duration").toDouble() - item.value("position").toDouble()) / 60);
                    where << QStringList{item.value("episode").toString(), left > 0 ? QString("%1 min left").arg(left) : QString()}.filter(QRegularExpression(".")).join(", ");
                }
                const auto titlesOf = [](const QVariantList &items) {
                    QStringList titles;
                    for (const auto &item : items)
                        titles << item.toMap().value("title").toString();
                    return titles;
                };
                text = Assistant::library(apps, games, watched(), where, titlesOf(watching.films()), titlesOf(watching.series()), watching.genres());
            }
        }
        translator.speaking(false);
        return text;
    });
    watch = [&watching](const QString &spoken, std::function<void(const QString &, const QList<Offer> &)> done) { watching.watch(spoken, std::move(done)); };
    genreNamed = [&watching](const QString &words) { return watching.genreNamed(words); };
    resumed = [&](const QString &spoken) {
        const auto wanted = Intents::title(spoken);
        const auto items = watching.items();
        QStringList titles, open;
        QList<QVariantMap> candidates;
        for (const auto &entry : items) {
            const auto item = entry.toMap();
            // An episode has its number; a film has none.
            if (wanted.kind != Intents::Title::Any && (wanted.kind == Intents::Title::Film) != item.value("episode").toString().isEmpty())
                continue;
            candidates << item;
            titles << item.value("title").toString();
        }
        for (const auto &app : backend.running())
            open << app.toMap().value("name").toString();
        QString title = wanted.name.isEmpty() ? titles.value(0) : QString();
        if (!wanted.name.isEmpty()) {
            // Anything still open is there to go back to, films or not.
            if (const auto app = Intents::matchTitle(wanted.name, open); app.index >= 0 && app.confidence >= 0.85)
                title = open.at(app.index);
            else if (const auto match = Intents::matchTitle(wanted.name, titles); match.index >= 0 && match.confidence >= 0.85)
                title = titles.at(match.index);
        }
        if (title.isEmpty())
            return QString();
        // Opened again, a film would play twice.
        if (const int at = int(open.indexOf(title)); at >= 0) {
            backend.resume(at);
            if (titles.contains(title))
                QTimer::singleShot(800, &backend, [&] { backend.executeVoice(Intents::Play, {}, system); });
        } else {
            const auto item = candidates.at(titles.indexOf(title));
            watching.play(item.value("provider").toString(), item.value("id").toString());
        }
        return title;
    };
    watched = [&watching] {
        QStringList titles;
        for (const auto &item : watching.items())
            titles << item.toMap().value("title").toString();
        return titles;
    };
    Skills{backend, system, session, tv, voice, speaker, assistant, drives, updater, rows, watching}.teach(controls);
    engine.rootContext()->setContextProperty("controls", &controls);
    watching.setMpvInput([&fileBrowser] { return fileBrowser.mpvInputArguments(); });
    engine.rootContext()->setContextProperty("fileBrowser", &fileBrowser);
    // Snapshot the previous workspace before mapping a window that can change it.
    backend.prepareUi([&] {
        if (!backend.listen()) {
            QTextStream(stderr) << QCoreApplication::translate("CLI", QT_TRANSLATE_NOOP("CLI", "Could not open the Couch command socket")) << '\n';
            return app.exit(1);
        }
        backend.showWhenMapped(request != "desktop");
        engine.load(QUrl("qrc:/Main.qml"));
        if (engine.rootObjects().isEmpty())
            return app.exit(1);

        // A theme switch crossfades: picture the window in its old colors right
        // before they change, and let the QML fade that picture out.
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        // Which of the screens is the TV, to know the input it is on.
        tv.setScreen([window = QPointer<QQuickWindow>(window)] {
            return window && window->screen() ? window->screen()->name() : QString();
        });
        window->installEventFilter(&voice);
        window->installEventFilter(new AcceptKeys(&gamepad, window));
        QObject::connect(&theme, &Theme::aboutToChange, window, [window, snapshots] {
            if (!window->isVisible())
                return;
            snapshots->image = window->grabWindow();
            QMetaObject::invokeMethod(window, "crossfade");
        });

        using Layer = LayerShellQt::Window;
        // Configure each surface while hidden, before Wayland creates its role.
        auto loadOverlay = [&engine, &backend, &voice](const QString &name, Layer::Anchors anchors,
                                     Layer::KeyboardInteractivity keyboard, const QString &scope) {
            const auto count = engine.rootObjects().size();
            engine.load(QUrl("qrc:/" + name + ".qml"));
            if (engine.rootObjects().size() == count)
                return false;
            auto *overlay = qobject_cast<QWindow *>(engine.rootObjects().last());
            overlay->installEventFilter(&voice);
            if (QGuiApplication::platformName().startsWith("wayland")) {
                auto *layer = Layer::get(overlay);
                layer->setLayer(Layer::LayerOverlay);
                layer->setAnchors(anchors);
                layer->setExclusiveZone(-1);
                layer->setKeyboardInteractivity(keyboard);
                layer->setScope(scope);
                layer->setWantsToBeOnActiveScreen(true);
            }
            // The edge margin for TVs that crop the picture keeps the overlays
            // inside what the TV shows, as it does the home.
            if (QGuiApplication::platformName().startsWith("wayland")) {
                auto applyOverscan = [overlay, &backend] {
                    const QSize size = overlay->screen() ? overlay->screen()->size() : QSize();
                    const int x = qRound(size.width() * backend.overscan() / 100);
                    const int y = qRound(size.height() * backend.overscan() / 100);
                    Layer::get(overlay)->setMargins(QMargins(x, y, x, y));
                };
                applyOverscan();
                QObject::connect(&backend, &Backend::tilesChanged, overlay, applyOverscan);
            }
            return true;
        };
        if (!loadOverlay("AppPanel", {Layer::AnchorTop, Layer::AnchorBottom, Layer::AnchorLeft, Layer::AnchorRight},
                         Layer::KeyboardInteractivityExclusive, "couch-panel")
            || !loadOverlay("AppKeyboard", {Layer::AnchorBottom, Layer::AnchorLeft, Layer::AnchorRight},
                            Layer::KeyboardInteractivityNone, "couch-keyboard")
            || !loadOverlay("MouseIndicator", Layer::AnchorTop, Layer::KeyboardInteractivityNone, "couch-mouse")
            || !loadOverlay("VoiceIndicator", Layer::AnchorBottom, Layer::KeyboardInteractivityNone, "couch-voice"))
            return app.exit(1);

        voice.detect();

        // For checking the look offscreen, never on a desktop: COUCH_GRAB
        // names a PNG to save the window to, after the controller presses
        // listed in COUCH_GRAB_PRESS ("Down,R1,Accept"), then Couch quits.
        // `omarchy agent look app` asks the same with its own names: keys in
        // OMARCHY_LOOK_KEYS ("Down Return"), a size, and a wait.
        const bool look = qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
        const QString grab = qEnvironmentVariable(look ? "OMARCHY_LOOK_SCREENSHOT" : "COUCH_GRAB");
        if (!grab.isEmpty() && QGuiApplication::platformName() == "offscreen") {
            // COUCH_GRAB_RADIUS stands in for Hyprland's rounding.
            if (qEnvironmentVariableIsSet("COUCH_GRAB_RADIUS"))
                theme.previewRadius(qEnvironmentVariableIntValue("COUCH_GRAB_RADIUS"));
            QStringList presses{"None"};
            if (look) {
                const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
                if (size.size() == 2)
                    window->resize(size[0].toInt(), size[1].toInt());
                for (const QString &key : qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts))
                    presses << Gamepad::pressForKey(key);
            } else {
                for (const QString &press : qEnvironmentVariable("COUCH_GRAB_PRESS").split(',', Qt::SkipEmptyParts))
                    presses << press.trimmed();
            }
            const int settle = look && qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS")
                ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1200;
            QTimer::singleShot(3000, window, [window, grab, presses, settle, &app] {
                // A beat between presses, as a person gives: pages that
                // slide in take no presses until they have.
                for (int i = 0; i < presses.size(); ++i)
                    QTimer::singleShot(300 * i, window, [window, press = presses.at(i)] {
                        QMetaObject::invokeMethod(window, "press", Q_ARG(QVariant, press));
                    });
                QTimer::singleShot(300 * presses.size() + settle, window, [window, grab, &app] {
                    // A field left in use after it is hidden keeps the left and
                    // right arrows for itself: the tests look for this line.
                    if (const auto *item = window->activeFocusItem(); item && !item->isVisible() && item->inherits("QQuickTextInput"))
                        qWarning("QML: a hidden text field still has the keyboard");
                    window->grabWindow().save(grab);
                    app.quit();
                });
            });
        }

        auto updateMouseInput = [&] {
            gamepad.setMouseInput(backend.mouseMode() && !backend.keyboardShown() && !backend.panelShown());
        };
        QObject::connect(&backend, &Backend::mouseModeChanged, &gamepad, updateMouseInput);
        QObject::connect(&backend, &Backend::keyboardChanged, &gamepad, updateMouseInput);
        QObject::connect(&backend, &Backend::panelChanged, &gamepad, updateMouseInput);
        QObject::connect(&backend, &Backend::panelChanged, &typer, [&] {
            if (backend.panelShown())
                typer.discardPending();
        });
        QObject::connect(&backend, &Backend::appInputTargetChanged, &typer, &Typer::discardPending);
        QObject::connect(&gamepad, &Gamepad::mouseMotion, &backend, [&](int dx, int dy, int sx, int sy) {
            backend.pointer().move(dx, dy);
            backend.pointer().scroll(sx, sy);
            backend.checkPointer();
        });
        QObject::connect(&gamepad, &Gamepad::mouseButton, &backend, [&](int button, bool pressed) {
            backend.pointer().button(Pointer::Button(button), pressed);
            backend.checkPointer();
        });
        QObject::connect(&gamepad, &Gamepad::mousePressed, &typer, [&](int button) {
            switch (button) {
            case Gamepad::Up: typer.key("Up"); break;
            case Gamepad::Down: typer.key("Down"); break;
            case Gamepad::Left: typer.key("Left"); break;
            case Gamepad::Right: typer.key("Right"); break;
            case Gamepad::Back: typer.browserBack(); break;
            }
        });
        QObject::connect(&gamepad, &Gamepad::pressed, &backend, [&, window](int button) {
            if (window->isActive() || backend.panelShown() || backend.keyboardShown() || backend.screensaver())
                return;
            if (button == Gamepad::L3)
                backend.showKeyboard();
            else if (button == Gamepad::Select)
                backend.toggleMouseMode();
            else if (backend.tvPageInFront() && !backend.mouseMode()) {
                static const QHash<int, QString> keys{{Gamepad::Up, "Up"}, {Gamepad::Down, "Down"}, {Gamepad::Left, "Left"},
                                                      {Gamepad::Right, "Right"}, {Gamepad::Accept, "Return"}, {Gamepad::Back, "Escape"}};
                if (keys.contains(button) && !(button == Gamepad::Accept && voice.accept()))
                    typer.key(keys.value(button));
            }
        });

        // The TV's remote (over CEC): on Couch it acts like the controller; over
        // an app, the arrows, OK and Back reach the app as keys, and Home is
        // the return combo there too.
        QObject::connect(&tv, &TvControl::remoteKey, &gamepad, [&, window](const QString &key) {
            if (key == "home") {
                emit gamepad.returnRequested();
                return;
            }
            // Its own remote already drives the TV's own apps.
            if (tv.tvAppShown())
                return;
            if (key == "play" || key == "pause" || key == "stop") {
                backend.remoteMedia(key);
                return;
            }
            static const QHash<QString, int> buttons{{"up", Gamepad::Up},     {"down", Gamepad::Down},
                                                     {"left", Gamepad::Left}, {"right", Gamepad::Right},
                                                     {"ok", Gamepad::Accept}, {"back", Gamepad::Back}};
            static const QHash<QString, QString> keys{{"up", "Up"},   {"down", "Down"},     {"left", "Left"},
                                                      {"right", "Right"}, {"ok", "Return"}, {"back", "Escape"}};
            if (key == "ok" && voice.accept())
                return;
            if (window->isActive() || backend.panelShown() || backend.screensaver()) {
                emit gamepad.pressed(buttons.value(key));
                // CEC reports whole presses, so its OK is always a short one.
                if (key == "ok")
                    emit gamepad.acceptReleased();
            } else {
                typer.key(keys.value(key));
            }
        });
    });

    return app.exec();
}
