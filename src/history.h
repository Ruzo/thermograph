#pragma once
#include <QFile>
#include <QJsonObject>
#include <QString>

class History {
public:
    static constexpr int interval = 10;
    static constexpr int retention = 24 * 3600;
    // A last sample older than this many seconds is no longer a current reading.
    static constexpr int fresh = 25;
    // Goes up only when a field of report() is renamed, removed or changes meaning.
    static constexpr int formatVersion = 1;
    static QString location();
    explicit History(QString path = location()) : path(path) {}
    void save(QJsonObject sample) const;
    QJsonObject load(qint64 now, qint64 selected = 0) const;
    // What `status --json` and `history --json` print. Never throws: when nothing
    // is being recorded it says why, and holds no readings.
    QJsonObject report(qint64 now, bool series) const;

private:
    QJsonValue lastTime(qint64 now) const;
    QString path;
};

// Held by the one recorder of a history folder for as long as it runs.
class RecorderLock {
public:
    explicit RecorderLock(const QString &folder) : file(folder + "/recorder.lock") {}
    void take();
    // Asks without taking the lock, so a check never stops a recorder from starting.
    bool held();

private:
    QFile file;
};

int command(const QString &action);
