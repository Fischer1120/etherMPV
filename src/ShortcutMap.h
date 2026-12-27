#pragma once

#include <QObject>
#include <QVariantList>

class ShortcutMap final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList actions READ actions NOTIFY changed)

public:
    explicit ShortcutMap(bool persistent = true);
    QVariantList actions() const;
    QStringList sequences(const QString &action) const;
    Q_INVOKABLE QString assign(const QString &action, int index, int key, int modifiers);
    Q_INVOKABLE void remove(const QString &action, int index);
    Q_INVOKABLE void reset();

signals:
    void changed();

private:
    struct Action {
        QString name;
        QString label;
        QStringList defaults;
        QStringList bindings;
    };
    Action *find(const QString &name);
    void save(const Action &action);
    const bool persistent;
    QList<Action> entries;
};
