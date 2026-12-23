#include "terminal.h"

#include <QDir>
#include <QFile>
#include <QSet>

#include <fcntl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

QString Terminal::job(const QString &command, const QString &ttyFile) {
    return (ttyFile.isEmpty() ? QString() : "tty > " + ttyFile + "; ") + command + " && exit";
}

bool Terminal::sudoWaits(const QString &proc, int terminal) {
    QSet<int> sudos, parents;
    for (const auto &entry : QDir(proc).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool process = false;
        const int pid = entry.toInt(&process);
        QFile file(proc + '/' + entry + "/stat");
        if (!process || !file.open(QIODevice::ReadOnly))
            continue;
        // "pid (name) state parent group session terminal ..."; a name may
        // have spaces and brackets of its own.
        const QByteArray stat = file.readAll();
        const int end = stat.lastIndexOf(')');
        const auto fields = stat.mid(end + 2).split(' ');
        if (end < 0 || fields.size() < 5)
            continue;
        parents << fields.at(1).toInt();
        const QByteArray name = stat.mid(stat.indexOf('(') + 1, end - stat.indexOf('(') - 1);
        if (name == "sudo" && fields.at(4).toInt() == terminal)
            sudos << pid;
    }
    return !(sudos - parents).isEmpty();
}

bool Terminal::asksPassword(const QString &ttyFile) {
    QFile file(ttyFile);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray tty = file.readAll().trimmed();
    if (!tty.startsWith("/dev/pts/"))
        return false;
    const int terminal = ::open(tty.constData(), O_RDONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (terminal < 0)
        return false;
    // What is typed does not show: that alone is also any "press a key".
    struct stat device {};
    termios mode {};
    const bool hidden = tcgetattr(terminal, &mode) == 0 && !(mode.c_lflag & ECHO);
    const bool known = fstat(terminal, &device) == 0;
    ::close(terminal);
    return hidden && known && sudoWaits("/proc", int(device.st_rdev));
}
