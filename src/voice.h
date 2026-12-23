#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <functional>

#include "intents.h"

class QProcess;

// When to stop listening after a remote's microphone key: it says when it is
// pressed and never when it is let go, so the end of the sentence is a pause.
class SpeechEnd {
public:
    enum State { Waiting, Speaking, Finished, Silent };
    // One look at the sound: how loud (0 to 1), and how long since the start.
    State feed(qreal level, qint64 elapsed);

private:
    qreal m_loudest = 0;
    int m_loud = 0;       // loud looks so far: a click of the key is not speech
    qint64 m_lastLoud = 0;
};

class Voice : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY readinessChanged)
    // The program that turns speech into text, "voxtype" or "superwhisper".
    Q_PROPERTY(QString engine READ engine NOTIFY readinessChanged)
    // Superwhisper is there, so where it works can be picked.
    Q_PROPERTY(bool canCloud READ canCloud NOTIFY readinessChanged)
    // Voxtype set to English only (Omarchy's default, base.en): commands in
    // another language would not be understood.
    Q_PROPERTY(bool englishOnly READ englishOnly NOTIFY readinessChanged)
    // The program's language setting ("it", "en", "it,en", "auto"); empty with
    // another engine, whose language is the model's own.
    Q_PROPERTY(QString language READ language NOTIFY readinessChanged)
    // Every language the program can be set to, as codes.
    Q_PROPERTY(QStringList languages READ languages NOTIFY readinessChanged)
    // A change of language is under way (a config write and a restart).
    Q_PROPERTY(bool changingLanguage READ changingLanguage NOTIFY readinessChanged)
    Q_PROPERTY(QString message READ message NOTIFY feedbackChanged)
    Q_PROPERTY(QString sentence READ sentence NOTIFY feedbackChanged)
    // The message is an answer, to be read, and not a word on what is going on.
    Q_PROPERTY(bool answering READ answering NOTIFY feedbackChanged)
    // The message is what the assistant is doing right now, such as a search.
    Q_PROPERTY(bool working READ working NOTIFY feedbackChanged)
    Q_PROPERTY(bool confirmationPending READ confirmationPending NOTIFY feedbackChanged)
    Q_PROPERTY(bool listening READ listening NOTIFY feedbackChanged)
    Q_PROPERTY(qreal level READ level NOTIFY feedbackChanged)
    // The last moments of sound, oldest first, 0 to 1: the waves the pill
    // draws while listening.
    Q_PROPERTY(QVariantList levels READ levels NOTIFY levelsChanged)
    // An on-screen keyboard is showing: holding to speak types the words
    // into its field instead of giving a command.
    Q_PROPERTY(bool dictation READ dictation NOTIFY dictationChanged)

public:
    explicit Voice(QObject *parent = nullptr);
    ~Voice() override;

    bool ready() const { return m_readiness == Ready; }
    QString engine() const { return m_superwhisper ? "superwhisper" : "voxtype"; }
    bool canCloud() const { return m_superwhisper && m_readiness != Missing; }
    // Which program to use, and whether Superwhisper's cloud may be: speech
    // never leaves the box unless it was asked to.
    void configure(const QString &engine, bool cloud);
    // Does what is missing to be ready: an install or a download, in a
    // terminal Couch opens (setupNeeded), or just a change of mode.
    Q_INVOKABLE void setUp();
    bool englishOnly() const { return m_englishOnly; }
    QString language() const { return m_language; }
    QStringList languages() const { return m_superwhisper ? m_languages : whisperLanguages(); }
    bool changingLanguage() const { return m_changingLanguage; }
    QString message() const { return m_message; }
    QString sentence() const { return m_sentence; }
    bool answering() const { return m_answering; }
    bool working() const { return m_working; }
    bool listening() const { return m_recording && !m_stopping; }
    qreal level() const { return m_level; }
    QVariantList levels() const { return m_levels; }
    bool dictation() const { return m_dictationClaims > 0; }
    // Asked before listening: false when the microphone is muted or there
    // is none, so the pill says so instead of recording silence.
    void setMicrophoneCheck(std::function<bool()> check) { m_microphoneOn = std::move(check); }

    Q_INVOKABLE void detect();
    // Each on-screen keyboard claims dictation while it shows and gives it
    // back when it hides, so several keyboards can come and go.
    Q_INVOKABLE void claimDictation(bool claim);
    // Sets Whisper's language. With Omarchy's English-only model the
    // multilingual one must be downloaded first, in a job Couch runs
    // (modelRequested); otherwise it is one config write, in the background.
    Q_INVOKABLE void setLanguage(const QString &language);
    void hold(const QString &source);
    void release(const QString &source, bool cancel = false);
    // One press to speak, for a key that cannot be held: listens until a
    // pause, or until pressed again.
    void toggle(const QString &source);
    void submit(const QString &sentence);
    bool confirmationPending() const;
    Q_INVOKABLE bool accept();
    // With an AI model to ask, what is no command goes to it (asked) and
    // comes back through answered() or, as a command, through obey().
    void setAssistant(bool on) { m_assistant = on; }
    void ask(const QString &sentence);
    void answered(const QString &text);
    // Something that waits for the user's yes, said or pressed; then confirmed().
    void propose(const QString &question);
    // The words being answered.
    QString question() const { return m_question; }
    // Still thinking, and what about.
    void progress(const QString &message);
    // While Couch asks "Which one?": takes what the user says if it is about
    // that, and says so.
    void setChooser(std::function<bool(const Intents::Result &, const QString &command, const QString &sentence)> choose) {
        m_choose = std::move(choose);
    }
    void obey(const QString &command);
    bool obeying() const { return m_obeying; }
    // Called around the making of an answer, whose words are then in the
    // language of the voice that reads them.
    void setAnswerScope(std::function<void(bool)> scope) { m_answerScope = std::move(scope); }
    // How long the sound that says it listens lasts, in milliseconds: the
    // microphone hears it too, and it is not speech.
    void setChime(int milliseconds) { m_chime = milliseconds; }
    // The end of a sentence: shows an outcome and has it read aloud.
    void conclude(const QString &message, const QString &sentence = {}, bool aloud = true);
    void microphoneResult(bool on);
    void feedback(const QString &message, const QString &sentence = {}, int duration = 2000);

    static QString transcript(const QString &output);
    // What Superwhisper says as JSON. `transcribe` answers at once with only
    // a session's number (0 if none); `read` has that session's words once
    // they are ready. Of `models show`, the mode in use ("cloud", "offline", "offline_lite")
    // and the best on-device mode whose models are downloaded.
    static int superwhisperSession(const QString &output);
    struct Heard { bool ready = false, failed = false; QString text; };
    static Heard superwhisperHeard(const QString &output, int session);
    static QStringList superwhisperLanguages(const QString &general);
    static QStringList whisperLanguages();
    // Whisper's, for a choice made before the voice works (the first run).
    Q_INVOKABLE QStringList anyLanguages() const { return whisperLanguages(); }
    static QString superwhisperMode(const QString &models);
    static QString superwhisperLocalMode(const QString &models);
    // Whether speech may go to a Superwhisper in this mode.
    static bool superwhisperAllowed(const QString &mode, bool cloud);
    // The script behind `couch voice setup <task>`; empty for another task.
    static QByteArray setupScript(const QString &task);
    static QString dictationText(const QString &transcript);
    // "auto", or language codes, one or more separated by commas.
    static bool validLanguage(const QString &language);

signals:
    void readinessChanged();
    void becameReady();
    void asked(const QString &sentence);
    // Words for Couch's own voice; and the user speaks, so it goes quiet.
    void said(const QString &text);
    void interrupted();
    void feedbackChanged();
    void settingsRequested();
    void levelsChanged();
    void dictationChanged();
    void modelRequested(const QString &language);
    // A task for Backend::openVoiceSetup.
    void setupNeeded(const QString &task);
    // Words to type into the field of the keyboard that is showing.
    void dictated(const QString &text);
    // A pressed after "the microphone is off".
    void microphoneRequested();
    void confirmed(const QString &sentence);
    void actionRequested(Intents::Action action, const QString &argument, const QString &sentence);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum Readiness { Missing, Unconfigured, Ready };
    void setReadiness(Readiness readiness);
    void stopRecording(bool discard);
    void recordingFinished(bool ok);
    enum class CommandResult { Ok, Failed, Unavailable, TimedOut };
    void transcriptionFinished(CommandResult result, const QString &output);
    void runChecked(const QStringList &arguments, int timeout,
                    std::function<void(CommandResult, const QString &)> done);
    void sampleLevel();
    void removeRecording();
    void interpret(const QString &sentence, bool spoken);
    void act(const QString &command, bool spoken, const QString &sentence);
    void confirm();
    void missed();
    void finishDetection(Readiness readiness);
    void detectVoxtype();
    void detectSuperwhisper();
    void selectMode(const QString &mode);
    void transcribe(const QStringList &arguments);
    void awaitWords(int session);
    void run(const QStringList &arguments, int timeout,
             const std::function<void(bool, const QString &)> &done);

    Readiness m_readiness = Missing;
    bool m_superwhisper = false, m_cloud = false;
    // An on-device mode of Superwhisper's that is ready to use, if any.
    QString m_localMode;
    bool m_englishOnly = false, m_englishModel = false, m_changingLanguage = false;
    QString m_language;
    QStringList m_languages;
    QElapsedTimer m_waiting; // for Superwhisper's words
    bool m_detecting = false, m_detectAgain = false, m_detected = false;
    bool m_assistant = false, m_obeying = false, m_answering = false, m_working = false;
    QString m_question; // what the assistant is thinking about
    QString m_program;
    QString m_path, m_source, m_message, m_sentence, m_confirmationSentence, m_confirmationMessage;
    QProcess *m_recording = nullptr;
    bool m_confirmKey = false;
    int m_chime = 0;
    bool m_stopping = false, m_discard = false, m_transcribing = false;
    bool m_handsFree = false; // started by toggle(): nobody will let go
    SpeechEnd m_speech;
    // Whether the recording under way is dictation, fixed when it starts so
    // a keyboard closing mid-sentence does not turn the words into a command.
    bool m_dictating = false;
    int m_dictationClaims = 0;
    qreal m_level = 0;
    qint64 m_sampleOffset = 0;
    std::function<bool(const Intents::Result &, const QString &, const QString &)> m_choose;
    Intents::Action m_pendingPower = Intents::Unknown;
    // What waits is something proposed, not a power action; and for how long.
    bool m_proposed = false;
    int m_patience = 5000;
    bool powerWaits() const { return m_powerDeadline.isValid() && m_powerDeadline.elapsed() < m_patience; }
    QElapsedTimer m_held, m_powerDeadline, m_settingsDeadline, m_microphoneDeadline;
    std::function<bool()> m_microphoneOn;
    std::function<void(bool)> m_answerScope;
    QVariantList m_levels;
    QTimer m_cap, m_meter, m_hide;
};
