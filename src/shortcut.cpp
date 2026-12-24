#include "shortcut.h"

#include <QFile>
#include <QProcess>
#include <QStandardPaths>

Shortcut::Shortcut(const QString &bindings, const QString &omarchy, const QString &hyprctl, QObject *parent)
    : QObject(parent),
      m_bindings(bindings.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/hypr/bindings.lua"
                                    : bindings),
      m_omarchy(omarchy), m_hyprctl(hyprctl) {}

QString Shortcut::run(const QString &program, const QStringList &arguments, bool *ok) const {
    QProcess process;
    process.start(program, arguments);
    const bool done = process.waitForFinished(5000) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    if (ok)
        *ok = done;
    return done ? QString::fromUtf8(process.readAllStandardOutput()) : QString();
}

void Shortcut::check() {
    bool ok = false;
    const QString list = run(m_omarchy, {"menu", "keybindings", "--print"}, &ok);
    m_state.clear();
    m_by.clear();
    if (ok && QFile::exists(m_bindings)) {
        m_state = "free";
        for (const QString &line : list.split('\n')) {
            const qsizetype arrow = line.indexOf(QChar(0x2192));
            if (arrow < 0 || line.left(arrow).simplified().toUpper() != "SUPER + M")
                continue;
            m_by = line.mid(arrow + 1).trimmed();
            m_state = m_by.startsWith("Songbook") ? "added" : "taken";
        }
    }
    emit changed();
}

QString Shortcut::add() {
    check();
    if (m_state == "added")
        return {};
    if (m_state != "free")
        return m_state == "taken" ? tr("Super + M is used for %1; nothing was changed").arg(m_by)
                                  : tr("The key bindings couldn't be read");
    QFile file(m_bindings);
    if (!file.open(QIODevice::ReadOnly))
        return tr("The key bindings couldn't be read");
    const QByteArray before = file.readAll();
    file.close();
    if (!file.open(QIODevice::Append)
        || file.write("\n-- Songbook: open or close the card.\no.bind(\"SUPER + M\", \"Songbook\", { launch = \"songbook toggle\" })\n") < 0)
        return tr("The key bindings couldn't be written");
    file.close();
    run(m_hyprctl, {"reload"});
    bool ok = false;
    const QString errors = run(m_hyprctl, {"configerrors"}, &ok).trimmed();
    if (ok && !errors.isEmpty()) {
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            file.write(before);
        file.close();
        run(m_hyprctl, {"reload"});
        check();
        return tr("Hyprland didn't accept it, so it was taken out again");
    }
    check();
    return {};
}
