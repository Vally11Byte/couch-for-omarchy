#pragma once

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QObject>
#include <QVariantList>

#include <functional>

class QProcess;

// Couch's own voice: reads its answers aloud with Piper, which runs on this
// PC. Piper and the voices live in Couch's data folder, apart from the system;
// nothing is there until the user sets it up.
class Speaker : public QObject {
    Q_OBJECT
    // Piper and the voice in use are both there.
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    // The voice in use: the one picked, or the one for the interface's language.
    Q_PROPERTY(QString voice READ voice NOTIFY changed)
    // Every language Piper speaks: code, name, and its voices (id, name, megabytes, installed).
    Q_PROPERTY(QVariantList languages READ languages NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool failed READ failed NOTIFY changed)

public:
    explicit Speaker(QObject *parent = nullptr);
    ~Speaker() override;

    bool ready() const { return m_ready; }
    QString voice() const { return m_voice.isEmpty() ? defaultVoice(m_language) : m_voice; }
    QVariantList languages() const { return m_languages; }
    bool loading() const { return m_loading; }
    bool failed() const { return m_failed; }
    void configure(bool on, const QString &voice, int speed);
    void setLanguage(const QString &language);

    // Looks at the disk again, after a download.
    Q_INVOKABLE void refresh();
    // The list of voices, from where Piper keeps them.
    Q_INVOKABLE void loadLanguages();
    // Downloads what is missing, in the background.
    Q_INVOKABLE void setUp();
    // A sentence to hear the voice and its speed by.
    Q_INVOKABLE void sample();
    // The same by another voice; one not on this PC yet is heard from the
    // sample its makers publish, so it can be picked before downloading it.
    Q_INVOKABLE void preview(const QString &voice, int speed);
    static QString sampleAddress(const QString &voice);
    // The speed a voice sounds natural at: some were recorded in a hurry.
    Q_INVOKABLE static int naturalSpeed(const QString &voice);
    void say(const QString &text);
    void stop();
    // As Voice's: the sample is in the voice's own language.
    void setAnswerScope(std::function<void(bool)> scope) { m_answerScope = std::move(scope); }

    // Raw sound of nothing, as pw-play takes it.
    static QByteArray silence(int rate, int milliseconds);
    static QString directory();
    static QString defaultVoice(const QString &language);
    // A voice for a language ("it", "pt-BR"): Couch's own for Italian and
    // English, else one of medium quality from the catalog; empty if none.
    static QString voiceFor(const QString &language, const QVariantList &catalog);
    Q_INVOKABLE QString voiceFor(const QString &language) const { return voiceFor(language, m_languages); }
    // Names go into paths, addresses, and a script, so only the known shape.
    static bool validVoice(const QString &voice);
    static QVariantList parseLanguages(const QByteArray &json);
    // A model may answer with Markdown, links, or emoji: what a voice can say.
    static QString speakable(const QString &text);
    // The script that does it.
    static QByteArray setupScript(const QString &voice);

signals:
    void changed();
    void setupNeeded(const QString &task);

private:
    void speak(const QString &text, const QString &voice, int speed);
    void markInstalled();
    static bool installed(const QString &voice);

    QNetworkAccessManager m_network;
    QVariantList m_languages;
    QString m_voice, m_language = "en";
    bool m_on = true, m_ready = false, m_loading = false, m_failed = false;
    int m_speed = 100;
    std::function<void(bool)> m_answerScope;
    QProcess *m_piper = nullptr, *m_player = nullptr;
};
