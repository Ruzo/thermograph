#pragma once
#include <QJsonObject>
#include <QString>

class History {
public:
    static constexpr int interval = 10;
    static constexpr int retention = 6 * 3600;
    static QString location();
    explicit History(QString path = location()) : path(path) {}
    void save(QJsonObject sample) const;
    QJsonObject load(qint64 now, qint64 selected = 0) const;

private:
    QString path;
};

int command(const QString &action);
