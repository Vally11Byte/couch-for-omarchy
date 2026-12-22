#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

// What the assistant can do in Couch: screens to open, settings to change,
// and things to do. Each says what it is to the model, checks what the model
// asks, and what lasts is done only after the user's yes. The items are in
// skills.cpp; here is what holds for all of them.
class Controls : public QObject {
    Q_OBJECT

public:
    enum Kind { Screen, Setting, Action };
    using Names = std::function<QStringList()>;
    struct Item {
        Kind kind = Screen;
        QString id;    // as the model writes it: "auto-sleep"
        QString about; // what it is, for the model, in English
        QString label; // its name in the interface, not yet translated
        // The values it takes; for an action, what it can act on. None: a
        // screen, or an action that needs nothing.
        Names values;
        // The second thing an action needs ("Netflix > Games").
        Names targets;
        std::function<QString()> value; // a setting's, now
        std::function<void(const QString &, const QString &)> run;
        std::function<bool()> shown; // whether it applies here
        // A value as the user reads it; the value itself without.
        std::function<QString(const QString &)> named;
        // Names of the user's own things: told only to a model that may know them.
        bool personal = false;
        bool free = false; // takes words of any kind
        bool asks = false; // wants the user's yes; every setting does
        // For an action, not yet translated; %1 is what it acts on, %2 the target.
        QString question, done;
        // Where a setting is in the panel, to show it.
        QString page, row;
    };
    struct Plan {
        bool known = false; // it is one of these, and not a voice command
        QString problem;    // for the model, in English
        QString question, done;
        bool asks = false;
        QList<std::function<void()>> steps;
        void run() const { for (const auto &step : steps) step(); }
    };

    explicit Controls(QObject *parent = nullptr) : QObject(parent) {}

    void add(const Item &item) { m_items << item; }
    const QList<Item> &items() const { return m_items; }

    // The commands of one answer: a single thing, or settings together.
    Plan plan(const QStringList &commands) const;
    // The model's list of one kind ("screens", "settings", "actions");
    // `names` when it may know the user's things.
    QString describe(Kind kind, bool names) const;
    // The screen or setting with that name, in the language in use, and how
    // sure it is; empty when none is.
    QString screenNamed(const QString &name, const std::function<QString(const char *)> &translated) const;

    static QStringList onOff() { return {"on", "off"}; }

signals:
    // A page of the panel ("panel:settings") or a screen, and the row to rest on.
    void screenRequested(const QString &screen, const QString &row);

private:
    const Item *find(Kind kind, const QString &id) const;
    static bool here(const Item &item) { return !item.shown || item.shown(); }
    static QString shownValue(const Item &item, const QString &value);
    // The one of `names` meant; empty if none.
    static QString meant(const QString &name, const QStringList &names);
    Plan planOne(const QString &command) const;

    QList<Item> m_items;
};
