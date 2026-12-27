#include "sampler.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <limits>
#include <sys/statvfs.h>
#include <unistd.h>

namespace {
QByteArray readFile(const QString &path, int limit = 65536) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(limit) : QByteArray();
}

QJsonValue sensor(const QString &path, int scale) {
    bool ok = false;
    const double value = readFile(path).trimmed().toDouble(&ok) / scale;
    if (!ok || value < 0 || value > (scale == 1 ? 50000 : 150))
        return QJsonValue::Null;
    return value;
}

struct Process {
    int pid, parent;
    QString name;
    qint64 start, ticks;
    bool zombie;
};

QHash<int, Process> userProcesses(const QString &root) {
    QHash<int, Process> result;
    const auto uid = getuid();
    for (const auto &dir : QDir(root).entryInfoList({"[0-9]*"}, QDir::Dirs, QDir::Unsorted)) {
        if (dir.ownerId() != uid)
            continue;
        const auto stat = readFile(dir.filePath() + "/stat");
        // comm can contain spaces and closing parentheses.
        int left = stat.indexOf('('), right = stat.lastIndexOf(')');
        if (left < 0 || right <= left)
            continue;
        const auto f = stat.mid(right + 2).split(' ');
        if (f.size() < 20)
            continue;
        const int pid = dir.fileName().toInt();
        result.insert(pid, {pid, f[1].toInt(), QString::fromUtf8(stat.mid(left + 1, right - left - 1)),
                            f[19].toLongLong(), f[11].toLongLong() + f[12].toLongLong(), f[0] == "Z"});
    }
    return result;
}

QHash<QByteArray, int> listeningPorts(const QString &root, bool &available) {
    QHash<QByteArray, int> ports;
    for (const QString name : {"/net/tcp", "/net/tcp6"}) {
        QFile table(root + name);
        if (!table.open(QIODevice::ReadOnly))
            continue;
        available = true;
        // Procfs reports a size of zero even when there are rows.
        while (true) {
            const auto line = table.readLine();
            if (line.isEmpty())
                break;
            const auto f = line.simplified().split(' ');
            if (f.size() > 9 && f[3] == "0A" && f[7].toUInt() == getuid())
                ports.insert("socket:[" + f[9] + "]", f[1].split(':').last().toInt(nullptr, 16));
        }
    }
    return ports;
}

int portFor(const QString &dir, const QHash<QByteArray, int> &ports) {
    int port = 0;
    if (ports.isEmpty())
        return port;
    for (const auto &fd : QDir(dir + "/fd").entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot)) {
        char link[128];
        const auto length = readlink(QFile::encodeName(dir + "/fd/" + fd), link, sizeof(link));
        if (length > 0) {
            int candidate = ports.value(QByteArray(link, length));
            if (candidate && (!port || candidate < port))
                port = candidate;
        }
    }
    return port;
}

bool isTest(const QString &name, const QString &args) {
    static const QRegularExpression names(
        "^(flutter_tester|dartvm|dartaotruntime|dart:.*|hottest|pytest.*|vitest.*|jest.*|.+[_.-]tests?|"
        "playwright.*|rspec|mocha|xctest|go[.]test)$",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tools(
        "(?:^|[ /])(?:pytest|vitest|jest|jest-worker|playwright/test|mocha|test[.]dart|test_runner[.]dart|"
        "unittest|[\\w.-]+_test[.]dart|(?:flutter|dart|cargo|go|npm|bun|yarn|pnpm) test)(?:[ ./]|$)",
        QRegularExpression::CaseInsensitiveOption);
    return names.match(name).hasMatch() || tools.match(args).hasMatch();
}

bool isDevServer(const QString &name, const QString &args, int port) {
    static const QRegularExpression runtime(
        "^(node.*|bun|deno|python.*|ruby.*|php.*|java|dart.*|go|rails|uvicorn|gunicorn|vite.*|next-server.*|"
        "http-server|webpack.*|esbuild|flask|puma.*|.*[-_]server|server)$");
    static const QRegularExpression tools("(?:^|[ /])(?:http[.]server|runserver|serve|(?:npm|pnpm|bun|yarn) (?:run "
                                          ")?dev|vite|webpack-dev-server|next dev|uvicorn|"
                                          "gunicorn|flask run|webdev serve|server[.][jt]s)(?:[ /]|$)");
    return (port && runtime.match(name).hasMatch()) || tools.match(args).hasMatch();
}
} // namespace

Sampler::Sampler(QString proc, QString hwmon) : proc(proc), hwmon(hwmon) {}

QJsonObject Sampler::heat() const {
    QJsonObject data;
    QMap<QString, QJsonValue> cards;
    for (const auto &dir : QDir(hwmon).entryInfoList({"hwmon*"}, QDir::Dirs)) {
        QString path = dir.filePath() + "/";
        const auto driver = readFile(path + "name").trimmed();
        if (driver == "applesmc") {
            data["fan"] = sensor(path + "fan1_input", 1);
            // The MacPro6,1 switch diode can appear twice. Prefer the iStat key,
            // falling back to its uppercase alias if the preferred input fails.
            for (const auto &label : QDir(path).entryList({"temp*_label"}, QDir::Files)) {
                const auto key = readFile(path + label).trimmed();
                if (key != "Te0t" && key != "Te0T")
                    continue;
                const auto value = sensor(path + label.chopped(5) + "input", 1000);
                if (!value.isDouble())
                    continue;
                data["pcieTemp"] = value;
                data["pcieSensor"] = QString::fromLatin1(key);
                if (key == "Te0t")
                    break;
            }
        } else if (driver == "coretemp") {
            for (const auto &label : QDir(path).entryList({"temp*_label"}, QDir::Files)) {
                if (readFile(path + label).startsWith("Package id")) {
                    data["cpuTemp"] = sensor(path + label.chopped(5) + "input", 1000);
                    break;
                }
            }
        } else if (driver == "amdgpu" || driver == "radeon" || driver == "nouveau") {
            // PCI address order survives hwmon renumbering on reboot.
            const QString address = QFileInfo(path + "device").canonicalFilePath();
            cards.insert(address.isEmpty() ? dir.filePath() : address, sensor(path + "temp1_input", 1000));
        }
    }
    int index = 0;
    for (auto i = cards.cbegin(); i != cards.cend() && index < 2; ++i) {
        const QString key = QString("gpu%1").arg(++index);
        data[key] = i.value();
        data[key + "Id"] = QFileInfo(i.key()).fileName();
    }
    return data;
}

Cpu Sampler::cpu(const QByteArray &line) {
    auto parts = line.simplified().split(' ');
    if (parts.size() < 9 || parts.first() != "cpu")
        return {};
    Cpu result;
    // Guest time is included in user and nice already.
    for (int i = 1; i <= 8; ++i)
        result.total += parts[i].toLongLong();
    result.busy = result.total - parts[4].toLongLong() - parts[5].toLongLong();
    return result;
}

QJsonValue Sampler::usage(Cpu old, Cpu now) {
    if (!old.total || now.total <= old.total || now.busy < old.busy)
        return QJsonValue::Null;
    return qMin(100., 100. * (now.busy - old.busy) / (now.total - old.total));
}

QJsonObject Sampler::memory(const QByteArray &data, const QByteArray &pressure) {
    QJsonObject result;
    QHash<QByteArray, qint64> bytes;
    for (const auto &line : data.split('\n')) {
        const auto fields = line.simplified().split(' ');
        if (fields.size() != 3 || fields[2] != "kB")
            continue;
        bool ok;
        const qint64 kib = fields[1].toLongLong(&ok);
        if (ok && kib >= 0 && kib <= std::numeric_limits<qint64>::max() / 1024)
            bytes.insert(fields[0], kib * 1024);
    }
    const auto total = bytes.value("MemTotal:", -1);
    const auto available = bytes.value("MemAvailable:", -1);
    if (total > 0 && available >= 0 && available <= total) {
        result["memory"] = 100. * (total - available) / total;
        result["ramBytes"] = total;
    }
    const auto swap = bytes.value("SwapTotal:", -1);
    const auto free = bytes.value("SwapFree:", -1);
    if (free >= 0 && free <= swap) {
        result["swapTotalBytes"] = swap;
        result["swapUsedBytes"] = swap - free;
        if (swap > 0)
            result["swap"] = 100. * (swap - free) / swap;
    }

    // Occupancy can stay high long after pressure subsides. PSI records the
    // share of time at least one task was stalled waiting for memory.
    for (const auto &line : pressure.split('\n')) {
        if (!line.startsWith("some "))
            continue;
        for (const auto &field : line.split(' ')) {
            if (!field.startsWith("avg10="))
                continue;
            bool ok;
            const double percent = field.mid(6).toDouble(&ok);
            if (ok && percent >= 0 && percent <= 100)
                result["memoryPressure"] = percent;
        }
    }
    return result;
}

QJsonObject Sampler::processes() {
    const auto list = userProcesses(proc);
    const double uptime = readFile(proc + "/uptime").split(' ').first().toDouble();
    if (list.isEmpty() || uptime <= 0)
        return {{"scanError", true}};
    const long hz = sysconf(_SC_CLK_TCK);
    bool portsAvailable = false;
    const auto ports = listeningPorts(proc, portsAvailable);
    QHash<QString, qint64> nextTicks;
    QList<QJsonObject> rows;
    for (const auto &p : list) {
        const qint64 age = qint64(uptime - double(p.start) / hz);
        if (p.zombie || age < 60 || p.name == "systemd")
            continue;
        const QString base = proc + "/" + QString::number(p.pid);
        const QString cwd = QFileInfo(base + "/cwd").symLinkTarget();
        const bool gone = cwd.endsWith(" (deleted)");
        // A long-running test under a live shell is not evidence of abandonment.
        // Also follow wrappers that were themselves adopted (e.g. npm -> sh -> node).
        int parent = p.parent;
        bool adopted = parent == 1;
        for (int depth = 0; depth < 6 && !adopted && list.contains(parent); ++depth) {
            const auto ancestor = list.value(parent);
            if (ancestor.name == "systemd") {
                adopted = true;
                break;
            }
            static const QRegularExpression wrapper("^(npm.*|pnpm.*|yarn.*|bun|node|sh|bash|zsh|dart.*|flutter.*|"
                                                    "python.*|pytest.*|vite.*|vitest.*|jest.*|make|env|setsid)$");
            if (!wrapper.match(ancestor.name).hasMatch())
                break;
            parent = ancestor.parent;
            adopted = parent == 1;
        }
        if (!gone && !adopted)
            continue;
        auto group = readFile(base + "/cgroup").trimmed().split('/').last();
        if (!gone && group.endsWith(".service"))
            continue;
        const QString args = QString::fromUtf8(readFile(base + "/cmdline", 4096).replace('\0', ' '));
        const bool test = isTest(p.name, args);
        const int port = portFor(base, ports);
        if (!test && !isDevServer(p.name, args, port))
            continue;
        QString key = QString::number(p.pid) + "-" + QString::number(p.start);
        QJsonObject row{{"pid", p.pid}, {"name", p.name}, {"age", age}, {"test", test},
                        {"gone", gone}, {"port", port},   {"cwd", cwd}};
        if (ticks.contains(key) && uptime > lastScan && p.ticks >= ticks[key])
            row["cpu"] = 100. * (p.ticks - ticks[key]) / hz / (uptime - lastScan);
        nextTicks.insert(key, p.ticks);
        rows.append(row);
    }
    ticks = nextTicks;
    lastScan = uptime;
    std::sort(rows.begin(), rows.end(),
              [](const auto &a, const auto &b) { return a["age"].toInteger() > b["age"].toInteger(); });
    QJsonArray result;
    for (const auto &row : rows)
        result.append(row);
    return {{"rows", result}, {"leftovers", result.size()}, {"portsMissing", !portsAvailable}};
}

QJsonObject Sampler::sample() {
    auto result = heat();
    const auto model = readFile("/sys/class/dmi/id/product_name").trimmed();
    result["machine"] = model.startsWith("MacPro") ? QString("Mac Pro") : QString::fromUtf8(model);
    result["time"] = QDateTime::currentSecsSinceEpoch();
    const auto now = cpu(readFile(proc + "/stat", 1024).split('\n').first());
    result["cpu"] = usage(previous, now);
    previous = now;
    struct statvfs fs{};
    if (statvfs(QFile::encodeName(QDir::homePath()), &fs) == 0) {
        result["free"] = qint64(fs.f_bavail * fs.f_frsize);
        result["capacity"] = qint64(fs.f_blocks * fs.f_frsize);
    }
    for (const auto &fields :
         {memory(readFile(proc + "/meminfo"), readFile(proc + "/pressure/memory")), processes()})
        for (auto it = fields.begin(); it != fields.end(); ++it)
            result[it.key()] = it.value();
    return result;
}
