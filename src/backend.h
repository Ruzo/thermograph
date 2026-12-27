#pragma once

#include "history.h"
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QJsonObject>
#include <QTimer>

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QJsonObject snapshot READ snapshot NOTIFY changed)
    Q_PROPERTY(bool stale READ stale NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    explicit Backend(const QString &path = History::location());
    QJsonObject snapshot() const { return data; }
    QString error() const { return problem; }
    bool stale() const;
    Q_INVOKABLE void inspect(qint64 selected);
    Q_INVOKABLE void restart();
    void refresh();

signals:
    void changed();

private:
    QString path, problem;
    QJsonObject data;
    qint64 selected = 0;
    QFileSystemWatcher files;
    QTimer timeout;
    QFutureWatcher<QJsonObject> reader;
    bool busy = false, pending = false;
};
