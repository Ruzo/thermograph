#include "history.h"
#include "sampler.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTimer>
#include <sqlite3.h>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>

namespace {
struct Database {
    Q_DISABLE_COPY(Database)
    sqlite3 *db = nullptr;
    Database(const QString &path, bool write) {
        const int mode = write ? SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE : SQLITE_OPEN_READONLY;
        if (sqlite3_open_v2(QFile::encodeName(path), &db, mode, nullptr) != SQLITE_OK) {
            std::runtime_error error(sqlite3_errmsg(db));
            sqlite3_close(db);
            throw error;
        }
        sqlite3_busy_timeout(db, 1500);
    }
    ~Database() { sqlite3_close(db); }
    void exec(const char *sql) {
        if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(db));
    }
};

struct Query {
    Q_DISABLE_COPY(Query)
    sqlite3_stmt *stmt = nullptr;
    Query(Database &d, const char *sql, qint64 time) {
        if (sqlite3_prepare_v2(d.db, sql, -1, &stmt, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(d.db));
        sqlite3_bind_int64(stmt, 1, time);
    }
    ~Query() { sqlite3_finalize(stmt); }
    bool next() {
        const int status = sqlite3_step(stmt);
        if (status != SQLITE_ROW && status != SQLITE_DONE)
            throw std::runtime_error(sqlite3_errmsg(sqlite3_db_handle(stmt)));
        return status == SQLITE_ROW;
    }
    QByteArray bytes(int col) const {
        const auto *blob = static_cast<const char *>(sqlite3_column_blob(stmt, col));
        return QByteArray(blob, sqlite3_column_bytes(stmt, col));
    }
};

void addTrend(Database &db, QJsonObject &sample, qint64 now) {
    if (!sample["free"].isDouble())
        return;
    // A trailing net rate keeps short-lived build spikes from dominating the display.
    // Do not extrapolate across a pause in collection or a volume change.
    Query points(db, "SELECT time, free, capacity FROM readings WHERE time>=? AND time<?2 ORDER BY time DESC",
                 now - 900);
    sqlite3_bind_int64(points.stmt, 2, now);
    qint64 start = now, before = 0;
    while (points.next()) {
        const auto t = sqlite3_column_int64(points.stmt, 0);
        if (start - t > 3 * History::interval || sqlite3_column_type(points.stmt, 1) == SQLITE_NULL ||
            sqlite3_column_int64(points.stmt, 2) != sample["capacity"].toInteger())
            break;
        before = sqlite3_column_int64(points.stmt, 1);
        start = t;
    }
    if (now - start >= 60) {
        sample["rate"] = (sample["free"].toInteger() - before) * 3600.0 / (now - start);
        sample["span"] = now - start;
    }
}
} // namespace

QString History::location() {
    return QStandardPaths::writableLocation(QStandardPaths::StateLocation) + "/history.sqlite";
}

void History::save(QJsonObject sample) const {
    const auto folder = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
        throw std::runtime_error("Cannot create history directory");
    Database db(path, true);
    db.exec("CREATE TABLE IF NOT EXISTS readings (time INTEGER PRIMARY KEY, free INTEGER, capacity INTEGER, "
            "metrics BLOB NOT NULL, processes BLOB NOT NULL)");
    db.exec("BEGIN IMMEDIATE");
    const auto now = sample["time"].toInteger();
    addTrend(db, sample, now);
    // Keep hundreds of process names and paths out of the hot path for chart reads.
    const auto rows = sample.take("rows").toArray();
    const auto processes = qCompress(QJsonDocument(rows).toJson(QJsonDocument::Compact), 1);
    const auto metrics = QJsonDocument(sample).toJson(QJsonDocument::Compact);
    Query insert(db, "INSERT OR REPLACE INTO readings VALUES (?, ?, ?, ?, ?)", now);
    if (sample["free"].isDouble()) {
        sqlite3_bind_int64(insert.stmt, 2, sample["free"].toInteger());
        sqlite3_bind_int64(insert.stmt, 3, sample["capacity"].toInteger());
    }
    sqlite3_bind_blob(insert.stmt, 4, metrics.constData(), metrics.size(), SQLITE_TRANSIENT);
    sqlite3_bind_blob(insert.stmt, 5, processes.constData(), processes.size(), SQLITE_TRANSIENT);
    insert.next();
    Query expire(db, "DELETE FROM readings WHERE time<? OR time>?2", now - retention);
    sqlite3_bind_int64(expire.stmt, 2, now);
    expire.next();
    db.exec("COMMIT");
}

QJsonObject History::load(qint64 now, qint64 selected) const {
    Database db(path, false);
    db.exec("BEGIN");
    Query records(db, "SELECT metrics FROM readings WHERE time>=? AND time<=?2 ORDER BY time", now - retention);
    sqlite3_bind_int64(records.stmt, 2, now);
    QJsonArray series;
    while (records.next())
        series.append(QJsonDocument::fromJson(records.bytes(0)).object());
    if (series.isEmpty())
        return {};
    const auto latest = series.last().toObject();
    const auto time = selected > 0 ? selected : latest["time"].toInteger();
    Query detail(db, "SELECT processes FROM readings WHERE time=?", time);
    QJsonObject result{{"samples", series}, {"latest", latest}};
    if (detail.next()) {
        result["rows"] = QJsonDocument::fromJson(qUncompress(detail.bytes(0))).array();
        result["rowTime"] = time;
    }
    return result;
}

int command(const QString &action) {
    try {
        History history;
        if (action == "record") {
            umask(0077);
            // A manual launch should never double the sampling rate or skew CPU deltas.
            const auto folder = QFileInfo(History::location()).absolutePath();
            QFile lock(folder + "/recorder.lock");
            if (!QDir().mkpath(folder) || !lock.open(QIODevice::ReadWrite))
                throw std::runtime_error("Cannot open recorder lock");
            if (flock(lock.handle(), LOCK_EX | LOCK_NB) != 0)
                throw std::runtime_error("Recorder already running");
            Sampler sampler;
            auto collect = [&] {
                try {
                    history.save(sampler.sample());
                } catch (const std::exception &ex) {
                    qCritical("%s", ex.what());
                    QCoreApplication::exit(1);
                }
            };
            QTimer timer;
            timer.setTimerType(Qt::PreciseTimer);
            QObject::connect(&timer, &QTimer::timeout, collect);
            timer.start(History::interval * 1000);
            QTimer::singleShot(0, collect);
            return QCoreApplication::exec();
        }
        if (action == "status" || action == "history") {
            auto result = history.load(QDateTime::currentSecsSinceEpoch());
            if (result.isEmpty())
                throw std::runtime_error("No readings in the last six hours");
            if (action == "status")
                result.remove("samples");
            puts(QJsonDocument(result).toJson(QJsonDocument::Compact).constData());
            return 0;
        }
        if (action == "--version") {
            puts("thermograph 0.2.0");
            return 0;
        }
        const bool help = action == "--help" || action == "-h";
        fputs("Usage: thermograph [open | record | status --json | history --json]\n", help ? stdout : stderr);
        return help ? 0 : 1;
    } catch (const std::exception &error) {
        qCritical("%s", error.what());
        return 1;
    }
}
