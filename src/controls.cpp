#include "controls.h"

#include "intents.h"

#include <QRegularExpression>

const Controls::Item *Controls::find(Kind kind, const QString &id) const {
    // "Auto sleep" and "auto_sleep" are "auto-sleep".
    static const QRegularExpression apart(R"([\s_-]+)");
    const QString wanted = id.trimmed().toLower().replace(apart, "-");
    for (const auto &item : m_items)
        if (item.kind == kind && item.id == wanted && here(item))
            return &item;
    return nullptr;
}

QString Controls::shownValue(const Item &item, const QString &value) {
    if (item.named)
        return item.named(value);
    return value == "on" ? tr("On") : value == "off" ? tr("Off") : value;
}

QString Controls::meant(const QString &name, const QStringList &names) {
    for (const auto &one : names)
        if (one.compare(name, Qt::CaseInsensitive) == 0)
            return one;
    const auto match = Intents::match(name, names);
    return match.index < 0 ? QString() : names.at(match.index);
}

Controls::Plan Controls::planOne(const QString &command) const {
    static const QRegularExpression line(R"(^(show|set|do)\s+([\w -]+?)\s*(?:[:=]\s*(.*))?$)",
                                         QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    const auto match = line.match(command.trimmed());
    Plan plan;
    if (!match.hasMatch())
        return plan;
    plan.known = true;
    const QString verb = match.captured(1).toLower();
    QString id = match.captured(2), words = match.captured(3).trimmed();
    static const QRegularExpression quotes(R"(^["<]+|[">]+$)");
    words.remove(quotes);

    if (verb == "show") {
        if (const auto *screen = find(Screen, id)) {
            plan.steps << [screen] { screen->run({}, {}); };
            plan.done = tr("Opening %1").arg(tr(screen->label.toUtf8().constData()));
        } else if (const auto *setting = find(Setting, id)) {
            plan.steps << [this, setting] { emit const_cast<Controls *>(this)->screenRequested(setting->page, setting->row); };
            plan.done = tr("Opening %1").arg(tr(setting->label.toUtf8().constData()));
        } else {
            plan.problem = QString("There is no screen \"%1\".").arg(id);
        }
        return plan;
    }

    if (verb == "set") {
        // "set auto-sleep 30", without the sign between.
        const auto *setting = find(Setting, id);
        if (!setting && words.isEmpty() && id.contains(' ')) {
            words = id.section(' ', -1);
            setting = find(Setting, id = id.section(' ', 0, -2));
        }
        if (!setting) {
            plan.problem = QString("There is no setting \"%1\".").arg(id);
            return plan;
        }
        const QStringList values = setting->values();
        QString value;
        if (values == onOff()) {
            const QString said = words.toLower();
            value = QStringList{"on", "true", "yes", "enabled", "1"}.contains(said) ? "on"
                  : QStringList{"off", "false", "no", "disabled", "0"}.contains(said) ? "off" : "";
        } else {
            // By its value, or as the screen names it. Numbers must be exact:
            // "20" is not nearly "120".
            for (const auto &one : values)
                if (one.compare(words, Qt::CaseInsensitive) == 0 || shownValue(*setting, one).compare(words, Qt::CaseInsensitive) == 0)
                    value = one;
            static const QRegularExpression number(R"(^[\d.,]+)");
            if (value.isEmpty() && !number.match(words).hasMatch())
                value = meant(words, values);
        }
        if (value.isEmpty()) {
            plan.problem = QString("\"%1\" does not take \"%2\"").arg(setting->id, words)
                + (setting->personal ? QString(".") : "; it takes one of: " + values.join(", ") + ".");
            return plan;
        }
        plan.asks = true;
        const QString name = tr(setting->label.toUtf8().constData());
        plan.question = tr("%1 to %2").arg(name, shownValue(*setting, value));
        if (value == setting->value()) {
            plan.done = tr("%1 is already set to %2").arg(name, shownValue(*setting, value));
            return plan;
        }
        plan.steps << [setting, value] { setting->run(value, {}); };
        plan.done = tr("Done");
        return plan;
    }

    const auto *action = find(Action, id);
    if (!action) {
        plan.problem = QString("There is no action \"%1\".").arg(id);
        return plan;
    }
    QString what, target;
    if (action->values) {
        what = action->targets ? words.section('>', 0, -2).trimmed() : words;
        const QStringList names = action->values();
        const QString found = meant(what, names);
        if (found.isEmpty() && !(action->free && !what.isEmpty())) {
            plan.problem = names.isEmpty() ? QString("There is nothing to do \"%1\" on.").arg(action->id)
                                           : QString("\"%1\" is none of those \"%2\" works on.").arg(what, action->id);
            return plan;
        }
        if (!found.isEmpty())
            what = found;
        if (action->targets) {
            const QStringList targets = action->targets();
            target = meant(words.section('>', -1).trimmed(), targets);
            if (target.isEmpty()) {
                plan.problem = QString("Write it as \"%1: <what> > <where>\".").arg(action->id)
                    + (action->personal ? QString() : " The second is one of: " + targets.join(", ") + ".");
                return plan;
            }
        }
    }
    plan.asks = action->asks;
    auto said = [&](const QString &text) {
        QString words = tr(text.toUtf8().constData());
        if (words.contains("%1"))
            words = target.isEmpty() ? words.arg(what) : words.arg(what, shownValue(*action, target));
        return words;
    };
    if (plan.asks)
        plan.question = said(action->question);
    plan.done = action->done.isEmpty() ? tr("Done") : said(action->done);
    plan.steps << [action, what, target] { action->run(what, target); };
    return plan;
}

Controls::Plan Controls::plan(const QStringList &commands) const {
    if (commands.isEmpty())
        return {};
    if (commands.size() == 1) {
        Plan plan = planOne(commands.first());
        if (plan.known && plan.problem.isEmpty() && commands.first().trimmed().startsWith("set", Qt::CaseInsensitive)) {
            plan.question = tr("Set %1?").arg(plan.question);
            plan.asks = !plan.steps.isEmpty();
        }
        return plan;
    }
    Plan all;
    QStringList changes;
    for (const auto &command : commands) {
        const Plan one = planOne(command);
        all.known = true;
        if (!one.known || !command.trimmed().startsWith("set", Qt::CaseInsensitive)) {
            all.problem = "Only several \"set\" commands can go together; anything else is one at a time.";
            return all;
        }
        if (!one.problem.isEmpty())
            return one;
        if (one.steps.isEmpty())
            continue;
        changes << one.question;
        all.steps << one.steps;
    }
    all.asks = !all.steps.isEmpty();
    all.question = tr("Set %1?").arg(changes.join(", "));
    all.done = all.asks ? tr("Done") : tr("It is already so");
    return all;
}

QString Controls::describe(Kind kind, bool names) const {
    auto quoted = [](const QStringList &list) {
        QStringList out;
        for (const auto &one : list.mid(0, 60))
            out << one.simplified().left(80);
        return out.join(", ");
    };
    QString lines;
    for (const auto &item : m_items) {
        if (item.kind != kind || !here(item))
            continue;
        const bool told = names || !item.personal;
        const QStringList values = item.values && told ? item.values() : QStringList();
        if (kind == Screen) {
            lines += "- " + item.id + (item.about.isEmpty() ? QString() : ": " + item.about) + '\n';
        } else if (kind == Setting) {
            lines += "- " + item.id + (told ? " = " + item.value() : QString()) + ": " + item.about
                + (values.isEmpty() ? QString(" (a name)") : " (" + quoted(values) + ")") + '\n';
        } else {
            lines += "- " + item.id + (item.values ? item.targets ? ": <what> > <where>" : ": <what>" : "") + ": " + item.about;
            if (!values.isEmpty())
                lines += " (" + quoted(values) + ")";
            if (item.targets && told)
                lines += ", where: " + quoted(item.targets());
            lines += '\n';
        }
    }
    if (kind == Screen)
        return "COMMAND: show <screen> opens one; given a setting's name, it opens where that setting is. The screens:\n" + lines
            + "Show a screen when the user wants to choose for themselves.";
    if (kind == Setting)
        return "COMMAND: set <setting> = <value> changes one; several changes asked together are several such lines and nothing else. "
               "Send it at once: Couch asks the user to confirm. The settings, with their value now:\n" + lines;
    return "COMMAND: do <action>: <what> does something; names are written as listed"
        + QString(names ? "" : ", or as the user said them when no list is given") + ". The actions:\n" + lines;
}

QString Controls::screenNamed(const QString &name, const std::function<QString(const char *)> &translated) const {
    QStringList labels, ids;
    for (const auto &item : m_items) {
        if (item.kind == Action || !here(item))
            continue;
        labels << translated(item.label.toUtf8().constData());
        ids << item.id;
    }
    const auto match = Intents::match(name, labels);
    return match.index < 0 || match.confidence < 0.85 ? QString() : ids.at(match.index);
}
