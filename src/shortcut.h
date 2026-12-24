#pragma once

#include <QObject>
#include <QString>

// Super+M on Omarchy: whether it opens Songbook, and adding it to the user's own
// Hyprland bindings, only when the user asks. Elsewhere there is nothing to show.
class Shortcut : public QObject {
    Q_OBJECT
    // "added", "free", "taken" (by takenBy), or "" where it can't be told.
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString takenBy READ takenBy NOTIFY changed)

public:
    explicit Shortcut(const QString &bindings = QString(), const QString &omarchy = QStringLiteral("omarchy"),
                      const QString &hyprctl = QStringLiteral("hyprctl"), QObject *parent = nullptr);

    QString state() const { return m_state; }
    QString takenBy() const { return m_by; }
    Q_INVOKABLE void check();
    // "" when done, else why not; the file is left as it was on any error.
    Q_INVOKABLE QString add();

signals:
    void changed();

private:
    QString run(const QString &program, const QStringList &arguments, bool *ok = nullptr) const;

    QString m_bindings, m_omarchy, m_hyprctl, m_state, m_by;
};
