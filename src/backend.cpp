#include "backend.h"
#include <QDateTime>
#include <QProcess>
#include <QtConcurrentRun>

Backend::Backend(const QString &path) : path(path) {
    connect(&reader, &QFutureWatcher<QJsonObject>::finished, this, [this] {
        busy = false;
        auto result = reader.result();
        problem = result["error"].toString();
        if (problem.isEmpty())
            data = result;
        if (files.files().isEmpty())
            files.addPath(this->path);
        emit changed();
        if (pending)
            refresh();
    });
    connect(&files, &QFileSystemWatcher::fileChanged, this, [this] { timeout.start(80); });
    connect(&timeout, &QTimer::timeout, this, &Backend::refresh);
    timeout.setSingleShot(true);
    refresh();
}

void Backend::refresh() {
    if (busy) {
        pending = true;
        return;
    }
    busy = true;
    pending = false;
    // Detect a stopped collector even when file notifications stop too.
    timeout.start(History::fresh * 1000);
    reader.setFuture(QtConcurrent::run([file = path, cursor = selected] {
        try {
            return History(file).load(QDateTime::currentSecsSinceEpoch(), cursor);
        } catch (const std::exception &e) {
            return QJsonObject{{"error", QString::fromUtf8(e.what())}};
        }
    }));
}

bool Backend::stale() const {
    return QDateTime::currentSecsSinceEpoch() - data["latest"].toObject()["time"].toInteger() > History::fresh;
}

void Backend::inspect(qint64 time) {
    selected = time;
    refresh();
}

void Backend::restart() {
    auto *start = new QProcess(this);
    connect(start, &QProcess::errorOccurred, this, [this, start](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            problem = start->errorString();
            emit changed();
            start->deleteLater();
        }
    });
    connect(start, &QProcess::finished, this, [this, start](int code) {
        if (code) {
            problem = QString::fromUtf8(start->readAllStandardError()).trimmed();
            emit changed();
        } else {
            timeout.start(500);
        }
        start->deleteLater();
    });
    start->start("systemctl", {"--user", "restart", "thermograph.service"});
}
