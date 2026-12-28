#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "sampler.h"
#include "theme.h"
#include "translator.h"
#include <QJsonArray>
#include <unistd.h>

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8() +
                       "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class ThermographTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void heatSeparatesTheTwoCardsAndPreservesMissingValues() {
        QTemporaryDir dir;
        auto device = [&](QString id, QByteArray type) {
            const QString d = dir.filePath(id);
            QDir().mkpath(d);
            write(d + "/name", type);
            return d;
        };
        auto gpu = device("hwmon3", "amdgpu");
        auto gpu2 = device("hwmon1", "amdgpu");
        QVERIFY(QFile::link(dir.filePath("0000:02:00.0"), gpu + "/device"));
        QVERIFY(QFile::link(dir.filePath("0000:06:00.0"), gpu2 + "/device"));
        QVERIFY(QDir().mkpath(dir.filePath("0000:02:00.0")));
        QVERIFY(QDir().mkpath(dir.filePath("0000:06:00.0")));
        write(gpu + "/temp1_input", "60100");
        write(gpu2 + "/temp1_input", "62000");
        auto cpu = device("hwmon4", "coretemp");
        write(cpu + "/temp1_label", "Core 0");
        write(cpu + "/temp1_input", "55000");
        write(cpu + "/temp2_label", "Package id 0");
        write(cpu + "/temp2_input", "65000");
        auto smc = device("hwmon5", "applesmc");
        write(smc + "/fan1_input", "921\n");
        Sampler sampler(dir.path(), dir.path());
        const auto heat = sampler.heat();
        QCOMPARE(heat["fan"].toInt(), 921);
        QCOMPARE(heat["cpuTemp"].toInt(), 65);
        QCOMPARE(heat["gpu1"].toDouble(), 60.1);
        QCOMPARE(heat["gpu2"].toInt(), 62);
        write(smc + "/fan1_input", "unreadable");
        QVERIFY(sampler.heat()["fan"].isNull());
    }

    void pcieSensorFollowsTheLabelAndFallsBackToItsAlias() {
        QTemporaryDir dir;
        const auto smc = dir.filePath("hwmon8");
        QVERIFY(QDir().mkpath(smc));
        write(smc + "/name", "applesmc\n");
        write(smc + "/temp98_label", "unrelated");
        write(smc + "/temp98_input", "109000");
        write(smc + "/temp2_label", "Te0T\n");
        write(smc + "/temp2_input", "95000\n");
        write(smc + "/temp5_label", "Te0t\n");
        write(smc + "/temp5_input", "94750\n");
        Sampler sampler(dir.path(), dir.path());
        auto reading = sampler.heat();
        QCOMPARE(reading["pcieSensor"].toString(), "Te0t");
        QCOMPARE(reading["pcieTemp"].toDouble(), 94.75);
        write(smc + "/temp5_input", "-127000");
        reading = sampler.heat();
        QCOMPARE(reading["pcieSensor"].toString(), "Te0T");
        QCOMPARE(reading["pcieTemp"].toDouble(), 95.);
        write(smc + "/temp2_input", "unavailable");
        QVERIFY(!sampler.heat().contains("pcieTemp"));
    }

    void swapAndStallsAreIndependentOfAvailableRam() {
        const auto data = Sampler::memory("MemTotal: 400 kB\nMemAvailable: 300 kB\nSwapTotal: 800 kB\n"
                                          "SwapFree: 100 kB\nSwapCached: 10 kB\n",
                                          "some avg10=0.12 avg60=1.25\nfull avg10=0.01\n");
        QCOMPARE(data["swapTotalBytes"].toInteger(), 800 * 1024);
        QCOMPARE(data["swapUsedBytes"].toInteger(), 700 * 1024);
        QCOMPARE(data["swap"].toDouble(), 87.5);
        QCOMPARE(data["memory"].toDouble(), 25.);
        QCOMPARE(data["memoryPressure"].toDouble(), 0.12);
        const auto disabled = Sampler::memory("SwapTotal: 0 kB\nSwapFree: 0 kB\n");
        QCOMPARE(disabled["swapTotalBytes"].toInteger(-1), 0);
        QVERIFY(!disabled.contains("swap"));
        QVERIFY(!disabled.contains("memoryPressure"));
        QVERIFY(Sampler::memory("SwapTotal: 1 kB\nSwapFree: 2 kB\n").isEmpty());
        QVERIFY(Sampler::memory("SwapTotal: 1 kB\nSwapFree: ? kB\n", "some avg10=?").isEmpty());
        QCOMPARE(Sampler::memory("SwapTotal: 1 kB\nSwapFree: 1 kB\n")["swap"].toDouble(-1), 0.);
    }

    void usageExcludesIoWaitAndAvoidsDoubleCountingGuestTime() {
        const auto first = Sampler::cpu("cpu  100 0 10 80 10 0 0 0 20 0");
        const auto next = Sampler::cpu("cpu  120 0 14 150 15 0 1 0 25 0");
        QVERIFY(Sampler::usage({}, first).isNull());
        QCOMPARE(Sampler::usage(first, next).toDouble(), 25.);
        QCOMPARE(Sampler::memory("MemTotal:   400 kB\nMemAvailable: 300 kB\n")["memory"].toDouble(), 25.);
        QVERIFY(Sampler::memory("MemTotal: 1000 kB").isEmpty());
    }

    void tracksOnlyLikelyLeftovers() {
        QTemporaryDir d;
        const auto hz = sysconf(_SC_CLK_TCK);
        auto make = [&](int pid, const QByteArray &name, int parent, int age, QByteArray args = {}) {
            const auto dir = d.filePath(QString::number(pid));
            QDir().mkpath(dir + "/fd");
            write(dir + "/stat", QByteArray::number(pid) + " (" + name + ") S " + QByteArray::number(parent) +
                                     " 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 " + QByteArray::number((1000 - age) * hz));
            write(dir + "/cmdline", args);
        };
        write(d.filePath("uptime"), "1000.0 0");
        QDir().mkpath(d.filePath("net"));
        write(d.filePath("net/tcp6"),
              "  1: 0000:1F90 0000:0 0A 0 0 0 " + QByteArray::number(getuid()) + " 0 728\n");
        make(2, "systemd", 1, 999);
        make(3, "terminal", 2, 950);
        make(4, "flutter_tester", 2, 850);
        make(5, "bash", 3, 700);
        make(6, "flutter_tester", 5, 600);
        make(7, "pytest", 1, 15);
        make(8, "node", 2, 90);
        QCOMPARE(symlink("socket:[728]", QFile::encodeName(d.filePath("8/fd/5"))), 0);
        make(9, "python3", 5, 120, "python3 -m http.server");
        QVERIFY(QFile::link(d.filePath("repo (deleted)"), d.filePath("9/cwd")));
        make(10, "python3", 2, 340, "python3 -m http.server");
        write(d.filePath("10/cgroup"), "0::/user.slice/web.service\n");
        make(11, "dart:test", 1, 420);
        make(12, "python3", 2, 360, "python3 -m pytest");
        Sampler sampler(d.path());
        const auto result = sampler.processes();
        const auto rows = result["rows"].toArray();
        QCOMPARE(rows.size(), 5);
        QCOMPARE(rows[0].toObject()["age"].toInt(), 850);
        QCOMPARE(rows[1].toObject()["name"].toString(), "dart:test");
        QVERIFY(rows[2].toObject()["test"].toBool());
        QVERIFY(rows[3].toObject()["gone"].toBool());
        QCOMPARE(rows[4].toObject()["port"].toInt(), 8080);
        QVERIFY(!rows[4].toObject()["test"].toBool());
        write(d.filePath("uptime"), "1010.0 0");
        const auto again = sampler.processes()["rows"].toArray();
        QCOMPARE(again[0].toObject()["cpu"].toDouble(-1), 0.);
        QCOMPARE(again[0].toObject()["age"].toInt(), 860);
    }

    void historyRetainsRowsAndSignedRateAcrossRestart() {
        QTemporaryDir d;
        const auto path = d.filePath("history.sqlite");
        History db(path);
        QJsonArray rows;
        for (int i = 0; i < 310; ++i)
            rows.append(QJsonObject{{"pid", 1000 + i}, {"age", 900 - i}});
        for (int i = 0; i <= 6; ++i)
            db.save({{"time", 100 + i * 10},
                     {"fan", 800 + i},
                     {"capacity", 9000},
                     {"free", 8000 - i * 10},
                     {"rows", i ? QJsonArray{} : rows}});
        auto past = History(path).load(160, 100);
        QCOMPARE(past["rows"].toArray().size(), 310);
        QCOMPARE(past["rows"].toArray().last().toObject()["age"].toInt(), 591);
        QCOMPARE(past["samples"].toArray().first().toObject()["fan"].toInt(), 800);
        QCOMPARE(past["latest"].toObject()["rate"].toInt(), -3600);
        QCOMPARE(past["latest"].toObject()["span"].toInt(), 60);
        QVERIFY(!past["samples"].toArray()[5].toObject().contains("rate"));
        db.save({{"time", 170}, {"capacity", 9000}, {"free", 8070}});
        QCOMPARE(db.load(170)["latest"].toObject()["rate"].toInt(), 3600);
        QVERIFY(db.load(170)["rows"].toArray().isEmpty());
        db.save({{"time", 400}, {"capacity", 9000}, {"free", 6000}});
        QVERIFY(!db.load(400)["latest"].toObject().contains("rate"));
        db.save({{"time", History::retention + 165}});
        QCOMPARE(db.load(History::retention + 165)["samples"].toArray().size(), 3);
        QVERIFY(db.load(1000)["samples"].toArray().size() == 2);
    }

    void recorderUsesTrailingFifteenMinutes() {
        QTemporaryDir d;
        History db(d.filePath("history.sqlite"));
        for (int i = 0; i <= 930; i += 30)
            db.save({{"time", i}, {"capacity", 10000}, {"free", i ? 4000 - i : 9000}});
        auto latest = db.load(930)["latest"].toObject();
        QCOMPARE(latest["span"].toInt(), 900);
        QCOMPARE(latest["rate"].toInt(), -3600);
    }

    void reportKeepsItsFieldsOnAMachineWithoutSensors() {
        // These names are what other programs read. Removing or renaming one
        // needs a new History::formatVersion.
        const QStringList reading{"capacity",       "cpu",           "cpuTemp",        "fan",        "free",
                                  "gpu1",           "gpu1Id",        "gpu2",           "gpu2Id",     "leftovers",
                                  "machine",        "memory",        "memoryPressure", "pcieSensor", "pcieTemp",
                                  "portsMissing",   "ramBytes",      "rate",           "scanError",  "span",
                                  "swap",           "swapTotalBytes", "swapUsedBytes", "time"};
        QTemporaryDir d, noSensors;
        const History history(d.filePath("history.sqlite"));
        RecorderLock lock(d.path());
        lock.take();
        Sampler sampler("/proc", noSensors.path());
        auto sample = sampler.sample();
        const auto now = sample["time"].toInteger();
        sample["rows"] = QJsonArray{QJsonObject{{"pid", 7}, {"name", "pytest"}}};
        for (int age : {60, 30})
            history.save({{"time", now - age}, {"free", sample["free"].toInteger() + age * 1000}, {"capacity", sample["capacity"]}});
        history.save(sample);

        const auto status = history.report(now, false);
        QCOMPARE(status.keys(), QStringList({"formatVersion", "lastSampleTime", "latest", "message", "recording",
                                             "rowTime", "rows"}));
        QCOMPARE(status["formatVersion"].toInt(), 1);
        QVERIFY(status["recording"].toBool());
        QVERIFY(status["message"].isNull());
        QCOMPARE(status["lastSampleTime"].toInteger(), now);
        QVERIFY(status["rows"].toArray()[0].toObject()["cpu"].isNull());
        const auto latest = status["latest"].toObject();
        QCOMPARE(latest.keys(), reading);
        for (const char *sensor : {"fan", "cpuTemp", "gpu1", "gpu1Id", "gpu2", "gpu2Id", "pcieTemp", "pcieSensor"})
            QVERIFY2(latest[QLatin1String(sensor)].isNull(), sensor);
        QCOMPARE(latest["free"], sample["free"]);
        QVERIFY(latest["free"].toInteger() > 0);
        QCOMPARE(latest["rate"].toInteger(), -3600000);

        const auto past = history.report(now, true);
        QCOMPARE(past["samples"].toArray().size(), 3);
        for (const auto &entry : past["samples"].toArray())
            QCOMPARE(entry.toObject().keys(), reading);
    }

    void reportHoldsNoReadingsWhenNothingIsRecorded() {
        QTemporaryDir d;
        const History history(d.filePath("history.sqlite"));
        auto verifyStopped = [&](qint64 now, const QJsonValue &last, const QString &reason) {
            const auto report = history.report(now, true);
            QCOMPARE(report["formatVersion"].toInt(), 1);
            QCOMPARE(report["recording"], QJsonValue(false));
            QVERIFY2(report["message"].toString().contains(reason), qPrintable(report["message"].toString()));
            QCOMPARE(report["lastSampleTime"], last);
            QVERIFY(report["latest"].isNull());
            QVERIFY(report["rows"].toArray().isEmpty());
            QVERIFY(report["samples"].isArray() && report["samples"].toArray().isEmpty());
        };
        verifyStopped(100, QJsonValue::Null, "not running");
        {
            RecorderLock lock(d.path());
            lock.take();
            QVERIFY(RecorderLock(d.path()).held());
            QVERIFY_THROWS_EXCEPTION(std::runtime_error, RecorderLock(d.path()).take());
            verifyStopped(100, QJsonValue::Null, "not saved a sample yet");
            history.save({{"time", 100}, {"fan", 900}});
            QVERIFY(history.report(100 + History::fresh, false)["recording"].toBool());
            verifyStopped(101 + History::fresh, 100, "26 seconds ago");
        }
        // The last sample is recent, but the recorder has gone.
        verifyStopped(101, 100, "not running");
        verifyStopped(100 + 2 * History::retention, 100, "not running");

        QVERIFY(write(d.filePath("history.sqlite"), QByteArray(4096, 'x')));
        RecorderLock lock(d.path());
        lock.take();
        verifyStopped(101, QJsonValue::Null, "Cannot read");
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(
            dir.path() + "/ru.json",
            R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"} ||
                                    value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void aDayOfSamplesIsDrawnWithItsSpikesAndGaps() {
        // One sample every 10 seconds, with a spike that lasts one sample and,
        // elsewhere, 50 seconds without a recorder. Both are narrower than a pixel.
        const int count = 24 * 360, spike = 3000, gap = 6000;
        QVariantList samples;
        for (int i = 0; i <= count; ++i)
            if (i <= gap || i >= gap + 5)
                samples << QVariantMap{{"time", i * 10}, {"fan", i == spike ? 1400 : 900 + i % 7}};
        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl("qrc:/Trace.qml"));
        QScopedPointer<QObject> trace(component.createWithInitialProperties(
            {{"width", 600},
             {"height", 100},
             {"metric", "fan"},
             {"ink", QColor("red")},
             {"view", QVariantMap{{"begin", 0}, {"end", count * 10}, {"samples", samples}}}}));
        QVERIFY2(trace, qPrintable(component.errorString()));
        const auto summary = trace->property("summary").value<QJSValue>().toVariant().toMap();
        QCOMPARE(summary["count"].toInt(), samples.size());
        QCOMPARE(summary["seconds"].toInt(), count * 10);
        QCOMPARE(summary["low"].toInt(), 900);
        QCOMPARE(summary["high"].toInt(), 1400);
        const auto points = summary["points"].toList();
        QVERIFY2(points.size() < 1900, qPrintable(QString::number(points.size())));
        QCOMPARE(points.last().toMap()["time"].toInt(), count * 10);
        QList<int> starts;
        bool spikeDrawn = false;
        int before = -1;
        for (const auto &entry : points) {
            const auto point = entry.toMap();
            const int time = point["time"].toInt();
            QVERIFY(time > before);
            before = time;
            spikeDrawn |= time == spike * 10 && point["value"].toInt() == 1400;
            if (point["gap"].toBool())
                starts << time;
        }
        QVERIFY(spikeDrawn);
        QCOMPARE(starts.size(), 2);
        QVERIFY(starts[1] >= (gap + 5) * 10 && starts[1] < (gap + 25) * 10);
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        const auto now = QDateTime::currentSecsSinceEpoch();
        const auto path = dir.filePath("history.sqlite");
        History history(path);
        history.save({{"time", now - 10},
                      {"fan", 876},
                      {"leftovers", 1},
                      {"rows", QJsonArray{QJsonObject{{"pid", 111},
                                                      {"name", "pytest"},
                                                      {"test", true},
                                                      {"age", 98},
                                                      {"port", 0},
                                                      {"gone", true},
                                                      {"cwd", "/tmp/repo"}}}}});
        history.save({{"time", now},
                      {"fan", 920},
                      {"pcieTemp", 94.75},
                      {"pcieSensor", "Te0t"},
                      {"swap", 87.5},
                      {"swapUsedBytes", 7000000000LL},
                      {"swapTotalBytes", 8000000000LL},
                      {"memoryPressure", 0.12},
                      {"leftovers", 0},
                      {"free", 75000000000LL},
                      {"capacity", 500000000000LL}});
        Backend backend(path);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *reading = item(window->contentItem(), "reading");
        QVERIFY(reading);
        QTRY_COMPARE(reading->property("text").toString(), QString("920 RPM"));
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(reading->property("text").toString(), QString("876 RPM"));
        auto *table = item(window->contentItem(), "table");
        QVERIFY(table);
        QTRY_COMPARE(table->property("count").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(table->property("count").toInt(), 0);
        QTest::keyClick(window, Qt::Key_4);
        QCOMPARE(window->property("period").toInt(), 3);
        QTest::keyClick(window, Qt::Key_5);
        QCOMPARE(window->property("period").toInt(), 4);
        auto *pcie = item(window->contentItem(), "pcieTemp");
        auto *context = item(window->contentItem(), "contextLabel");
        QVERIFY(pcie && context);
        QTest::mouseClick(window, Qt::LeftButton, {}, pcie->mapToScene({15, 15}).toPoint());
        QCOMPARE(reading->property("text").toString(), QString("94.75 °C"));
        QVERIFY(context->property("text").toString().contains("Te0t"));
        auto *swap = item(window->contentItem(), "swap");
        QVERIFY(swap);
        QTest::mouseClick(window, Qt::LeftButton, {}, swap->mapToScene({15, 15}).toPoint());
        QCOMPARE(reading->property("text").toString(), QString("87.5%"));
        QVERIFY(context->property("text").toString().contains("7.0 GB of 8.0 GB used"));
        QVERIFY(context->property("text").toString().contains("0.12%"));
        // Samples from before the update have no swap reading.
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(reading->property("text").toString(), QString("—"));
        QTest::keyClick(window, Qt::Key_Escape);
        auto *disk = item(window->contentItem(), "free");
        QVERIFY(disk);
        QTest::mouseClick(window, Qt::LeftButton, {}, disk->mapToScene({15, 15}).toPoint());
        QCOMPARE(window->property("metric").toString(), QString("free"));
        auto *chart = item(window->contentItem(), "chart");
        QVERIFY(chart);
        QTest::mouseClick(window, Qt::LeftButton, {}, chart->mapToScene({5, 15}).toPoint());
        QCOMPARE(window->property("pinned").toLongLong(), now - 10);
        QTest::keyClick(window, Qt::Key_Space);
        QTest::keyClick(window, Qt::Key_L);
        QCOMPARE(window->property("metric").toString(), QString("leftovers"));
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(reading->property("text").toString(), QString("920 RPM"));
        history.save({{"time", now}, {"fan", 950}});
        QTRY_COMPARE(reading->property("text").toString(), QString("950 RPM"));

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(ThermographTests)
#include "thermograph_tests.moc"
