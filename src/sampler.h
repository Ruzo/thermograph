#pragma once

#include <QHash>
#include <QJsonObject>
#include <QString>

struct Cpu {
    qint64 total = 0;
    qint64 busy = 0;
};

class Sampler {
public:
    explicit Sampler(QString proc = "/proc", QString hwmon = "/sys/class/hwmon");
    QJsonObject sample();
    QJsonObject heat() const;
    QJsonObject processes();
    static Cpu cpu(const QByteArray &line);
    static QJsonValue usage(Cpu previous, Cpu now);
    static QJsonObject memory(const QByteArray &data, const QByteArray &pressure = {});

private:
    QString proc, hwmon;
    Cpu previous;
    QHash<QString, qint64> ticks;
    double lastScan = 0;
};
