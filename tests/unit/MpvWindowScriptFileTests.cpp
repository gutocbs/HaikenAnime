#include <QLocalServer>
#include <QTemporaryDir>
#include <QtTest>

#include "../../src/infrastructure/recognition/mpv/MpvWindowPipes.h"
#include "../../src/infrastructure/recognition/mpv/MpvWindowScriptFile.h"

namespace {
QByteArray Read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void Write(const QString &path, const QByteArray &content) {
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}
}

class MpvWindowScriptFileTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void installsInTheFolderMpvReads_data();
    void installsInTheFolderMpvReads();
    void outdatedScriptIsReplaced();
    void removeDeletesOnlyTheScript();
    void removeWithoutAScriptSucceeds();
    void fileOfSomeoneElseIsKept();
    void changingTheExecutableMovesTheScript();
    void unknownFolderIsAnError();
    void unwritableFolderIsAnError();
    void listsOnlyThePipesOfTheScript();

private:
    [[nodiscard]] QString Path(const QString &relative) const { return directory->filePath(relative); }
    MpvWindowScriptFile Script(const QString &mpvHome = {}) const {
        return MpvWindowScriptFile({.mpvHome = mpvHome, .appData = Path(QStringLiteral("appdata"))});
    }

    std::unique_ptr<QTemporaryDir> directory;
    QString executable;
    QString installed;
    QString error;
};

void MpvWindowScriptFileTests::init() {
    directory = std::make_unique<QTemporaryDir>();
    executable = Path(QStringLiteral("bin/mpv.exe"));
    Write(executable, "program");
    installed = Path(QStringLiteral("appdata/mpv/scripts/haikenanime.lua"));
    error.clear();
}

void MpvWindowScriptFileTests::installsInTheFolderMpvReads_data() {
    QTest::addColumn<bool>("portable");
    QTest::addColumn<bool>("home");
    QTest::addColumn<QString>("folder");
    QTest::newRow("user folder") << false << false << QStringLiteral("appdata/mpv");
    QTest::newRow("portable") << true << false << QStringLiteral("bin/portable_config");
    QTest::newRow("MPV_HOME") << true << true << QStringLiteral("home");
}

void MpvWindowScriptFileTests::installsInTheFolderMpvReads() {
    QFETCH(bool, portable);
    QFETCH(bool, home);
    QFETCH(QString, folder);
    if (portable) QVERIFY(QDir().mkpath(Path(QStringLiteral("bin/portable_config"))));
    auto script = Script(home ? Path(QStringLiteral("home")) : QString());

    QVERIFY2(script.Install(executable, error), qPrintable(error));

    QVERIFY(Read(Path(folder + QStringLiteral("/scripts/haikenanime.lua"))).contains("haikenanime-mpv-window-"));
    QCOMPARE(QFile::exists(installed), !portable && !home);
}

void MpvWindowScriptFileTests::outdatedScriptIsReplaced() {
    Write(installed, "-- HaikenAnime: an older version\n");

    QVERIFY2(Script().Install(executable, error), qPrintable(error));

    QVERIFY(Read(installed).contains("input-ipc-server"));
}

void MpvWindowScriptFileTests::removeDeletesOnlyTheScript() {
    const auto other = Path(QStringLiteral("appdata/mpv/scripts/other.lua"));
    Write(other, "other");
    auto script = Script();
    QVERIFY(script.Install(executable, error));

    QVERIFY2(script.Remove(executable, error), qPrintable(error));

    QVERIFY(!QFile::exists(installed));
    QCOMPARE(Read(other), QByteArray("other"));
}

void MpvWindowScriptFileTests::removeWithoutAScriptSucceeds() {
    QVERIFY2(Script().Remove(executable, error), qPrintable(error));
    QVERIFY(!QFile::exists(Path(QStringLiteral("appdata"))));
}

void MpvWindowScriptFileTests::fileOfSomeoneElseIsKept() {
    Write(installed, "print('mine')");
    auto script = Script();

    QVERIFY(!script.Install(executable, error));
    QVERIFY(!error.isEmpty());
    QVERIFY(script.Remove(executable, error));

    QCOMPARE(Read(installed), QByteArray("print('mine')"));
}

void MpvWindowScriptFileTests::changingTheExecutableMovesTheScript() {
    const auto portable = Path(QStringLiteral("other/mpv.exe"));
    Write(portable, "program");
    QVERIFY(QDir().mkpath(Path(QStringLiteral("other/portable_config"))));
    auto script = Script();
    QVERIFY(script.Install(executable, error));

    QVERIFY(script.Install(portable, error));

    QVERIFY(!QFile::exists(installed));
    QVERIFY(QFile::exists(Path(QStringLiteral("other/portable_config/scripts/haikenanime.lua"))));
}

void MpvWindowScriptFileTests::unknownFolderIsAnError() {
    MpvWindowScriptFile script({});

    QVERIFY(!script.Install(executable, error));
    QVERIFY(!error.isEmpty());
}

void MpvWindowScriptFileTests::unwritableFolderIsAnError() {
    // A file where the folder should be.
    Write(Path(QStringLiteral("appdata/mpv")), "file");

    QVERIFY(!Script().Install(executable, error));
    QVERIFY(!error.isEmpty());
}

void MpvWindowScriptFileTests::listsOnlyThePipesOfTheScript() {
    const auto id = QString::number(QCoreApplication::applicationPid());
    const auto window = QStringLiteral("haikenanime-mpv-window-") + id;
    QLocalServer script;
    QLocalServer launched;
    QVERIFY(script.listen(window));
    QVERIFY(launched.listen(QStringLiteral("haikenanime-mpv-") + id));

    const auto pipes = ListMpvWindowPipes();

    QVERIFY(pipes.contains(window));
    QVERIFY(!pipes.contains(launched.serverName()));
    script.close();
    QVERIFY(!ListMpvWindowPipes().contains(window));
}

QTEST_GUILESS_MAIN(MpvWindowScriptFileTests)
#include "MpvWindowScriptFileTests.moc"
