#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonValue>
#include <QLocale>
#include <QTimer>
#include <QTranslator>

// Follows the language picked under Omarchy's Setup > Language. Catalogs are
// flat JSON objects from English source text to translation, one per Omarchy
// language code (i18n/da.json, i18n/pt-BR.json), so QML keeps plain
// qsTr("Save") and C++ keeps tr("Save"). A counted string,
// qsTr("%n clips", "", count), maps to an object of plural forms keyed by
// CLDR category ({"one": "%n klip", "other": "%n klip"}).
class Translator : public QTranslator {
    Q_OBJECT
    Q_PROPERTY(QString language READ language NOTIFY changed)
    // Omarchy's, whatever Couch is set to.
    Q_PROPERTY(QString systemLanguage READ systemLanguage NOTIFY changed)
    // The languages Couch has words for: "en" and those with a catalog.
    Q_PROPERTY(QStringList languages READ languages CONSTANT)

public:
    explicit Translator(const QString &languageFile = {}, const QString &catalogDirectory = ":/i18n",
                        QObject *parent = nullptr);

    QString language() const { return m_language; }
    QString systemLanguage() const { return m_system; }
    QStringList languages() const;
    // Couch in a language of its own, not Omarchy's; empty follows Omarchy.
    void setOverride(const QString &language);
    bool isEmpty() const override { return m_strings.isEmpty() && m_spoken.isEmpty(); }
    QString translate(const char *context, const char *sourceText, const char *disambiguation = nullptr,
                      int n = -1) const override;

    // While on, C++ strings come in this language instead: what Couch answers
    // aloud must suit the voice that reads it. Ignored without a catalog.
    void setSpokenLanguage(const QString &language);
    void speaking(bool on) { m_speaking = on; }
    // A text in another language than the interface's: what the user says
    // may be in the language they speak.
    QString in(const QString &language, const char *text) const;
    // Whether a translation context is a screen's (a QML file), not C++'s.
    static bool onScreen(const char *context);

    static QString readLanguage(const QString &path);
    static QString pluralCategory(const QString &language, long long count);
    static QLocale formatLocale(const QString &language);

signals:
    void changed();

private:
    void reload();

    QString m_languageFile;
    QString m_catalogDirectory;
    QString m_language, m_override, m_system;
    static QHash<QString, QJsonValue> catalog(const QString &directory, const QString &language);
    QHash<QString, QJsonValue> m_strings, m_spoken;
    QString m_spokenLanguage;
    bool m_speaking = false;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
