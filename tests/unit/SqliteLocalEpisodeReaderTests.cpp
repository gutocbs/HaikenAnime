#include <QSqlQuery>
#include <QSqlError>
#include <QTemporaryDir>
#include <QtTest>

#include "../../src/infrastructure/database/SqliteLocalEpisodeReader.h"
#include "../../src/infrastructure/database/SqliteDatabase.h"

class SqliteLocalEpisodeReaderTests final : public QObject {
    Q_OBJECT
private slots:
    void selectsSmallestEligibleEpisodeAndDeterministicCopy();
    void skipsUnavailableAndNonAssociatedFiles();
    void returnsNoEpisodeWhenProgressIsCurrent();
    void episodeCountRejectsInvalidMediaWithAMessage();
    void findsTheEpisodeOfAFile_data();
    void findsTheEpisodeOfAFile();
};

namespace {
void seedMedia(QSqlDatabase database, int id) {
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("INSERT INTO media (id, name, alternative_names, type, status) "
                                      "VALUES (%1, 'Example', '[]', 0, 0)").arg(id)));
}

void seedScan(QSqlDatabase database) {
    QSqlQuery query(database);
    QVERIFY(query.exec(QStringLiteral("INSERT INTO library_scans (id, root_path, started_at, status) "
                                      "VALUES (1, 'Q:\\', '2026-10-02T00:00:00Z', 'succeeded')")));
}

void seedFile(QSqlDatabase database, int id, int mediaId, int episode, QString path,
              QString state = QStringLiteral("associated"), int available = 1) {
    QSqlQuery query(database);
    query.prepare(QStringLiteral("INSERT INTO local_files "
        "(id, root_path, relative_path, normalized_relative_path, file_name, extension, size_bytes, modified_at, "
        "available, last_seen_scan_id, recognition_state, media_kind, episode, media_id) "
        "VALUES (:id, 'Q:\\', :path, :path, :path, '.mkv', 1, '2026-10-02T00:00:00Z', :available, 1, :state, 'anime', :episode, :media_id)"));
    query.bindValue(QStringLiteral(":id"), id);
    query.bindValue(QStringLiteral(":path"), path);
    query.bindValue(QStringLiteral(":available"), available);
    query.bindValue(QStringLiteral(":state"), state);
    query.bindValue(QStringLiteral(":episode"), episode);
    query.bindValue(QStringLiteral(":media_id"), mediaId);
    QVERIFY2(query.exec(), qPrintable(query.lastError().text()));
}

SqliteLocalEpisodeReader reader(QSqlDatabase database) {
    return SqliteLocalEpisodeReader(database);
}
}

void SqliteLocalEpisodeReaderTests::selectsSmallestEligibleEpisodeAndDeterministicCopy() {
    QTemporaryDir directory;
    SqliteDatabase database(directory.filePath(QStringLiteral("library.sqlite")));
    QVERIFY(database.open()); QVERIFY(database.migrate()); seedScan(database.connection()); seedMedia(database.connection(), 10);
    seedFile(database.connection(), 1, 10, 3, QStringLiteral("Z/03.mkv"));
    seedFile(database.connection(), 2, 10, 3, QStringLiteral("A/03.mkv"));
    seedFile(database.connection(), 3, 10, 4, QStringLiteral("04.mkv"));
    auto episodeReader = reader(database.connection()); LocalEpisode episode; QString error;
    QVERIFY2(episodeReader.readNextEpisode(10, 2, episode, error), qPrintable(error));
    QCOMPARE(episode.episode, 3); QCOMPARE(episode.path, QStringLiteral("Q:\\A/03.mkv"));
}

void SqliteLocalEpisodeReaderTests::skipsUnavailableAndNonAssociatedFiles() {
    QTemporaryDir directory; SqliteDatabase database(directory.filePath(QStringLiteral("library.sqlite")));
    QVERIFY(database.open()); QVERIFY(database.migrate()); seedScan(database.connection()); seedMedia(database.connection(), 10);
    seedFile(database.connection(), 1, 10, 1, QStringLiteral("01.mkv"), QStringLiteral("associated"), 0);
    seedFile(database.connection(), 2, 10, 2, QStringLiteral("02.mkv"), QStringLiteral("ambiguous"));
    seedFile(database.connection(), 3, 10, 3, QStringLiteral("03.mkv"));
    auto episodeReader = reader(database.connection()); LocalEpisode episode; QString error;
    QVERIFY2(episodeReader.readNextEpisode(10, 0, episode, error), qPrintable(error));
    QCOMPARE(episode.episode, 3);
}

void SqliteLocalEpisodeReaderTests::returnsNoEpisodeWhenProgressIsCurrent() {
    QTemporaryDir directory; SqliteDatabase database(directory.filePath(QStringLiteral("library.sqlite")));
    QVERIFY(database.open()); QVERIFY(database.migrate()); seedScan(database.connection()); seedMedia(database.connection(), 10);
    seedFile(database.connection(), 1, 10, 3, QStringLiteral("03.mkv"));
    auto episodeReader = reader(database.connection()); LocalEpisode episode; QString error;
    QVERIFY(!episodeReader.readNextEpisode(10, 3, episode, error)); QVERIFY(error.isEmpty());
}

void SqliteLocalEpisodeReaderTests::findsTheEpisodeOfAFile_data() {
    QTest::addColumn<QString>("path");
    QTest::addColumn<int>("episode");
    QTest::newRow("as stored") << QStringLiteral("Q:\\A\\03.mkv") << 3;
    QTest::newRow("other separators and case") << QStringLiteral("q:/a/03.MKV") << 3;
    QTest::newRow("same name in another folder") << QStringLiteral("Q:/B/03.mkv") << 4;
    QTest::newRow("same name outside the library") << QStringLiteral("D:/A/03.mkv") << 0;
    QTest::newRow("not associated") << QStringLiteral("Q:/A/05.mkv") << 0;
}

void SqliteLocalEpisodeReaderTests::findsTheEpisodeOfAFile() {
    QFETCH(QString, path);
    QFETCH(int, episode);
    QTemporaryDir directory;
    SqliteDatabase database(directory.filePath(QStringLiteral("library.sqlite")));
    QVERIFY(database.open());
    QVERIFY(database.migrate());
    seedScan(database.connection());
    seedMedia(database.connection(), 10);
    seedFile(database.connection(), 1, 10, 3, QStringLiteral("A/03.mkv"));
    seedFile(database.connection(), 2, 10, 4, QStringLiteral("B/03.mkv"));
    seedFile(database.connection(), 3, 10, 5, QStringLiteral("A/05.mkv"), QStringLiteral("ambiguous"));
    QSqlQuery names(database.connection());
    QVERIFY(names.exec(QStringLiteral("UPDATE local_files SET file_name = substr(relative_path, 3)")));
    LocalEpisode found;
    QString error;

    QCOMPARE(reader(database.connection()).FindByPath(path, found, error), episode > 0);

    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(found.episode, episode);
    QCOMPARE(found.mediaId, episode > 0 ? 10 : 0);
}

void SqliteLocalEpisodeReaderTests::episodeCountRejectsInvalidMediaWithAMessage() {
    QTemporaryDir directory;
    SqliteDatabase database(directory.filePath(QStringLiteral("library.sqlite")));
    QVERIFY(database.open());
    QVERIFY(database.migrate());
    auto episodeReader = reader(database.connection());
    int count = 7;
    QString error;

    QVERIFY(!episodeReader.readAvailableEpisodeCount(0, count, error));

    QCOMPARE(count, 0);
    QVERIFY(!error.isEmpty());
}

QTEST_MAIN(SqliteLocalEpisodeReaderTests)
#include "SqliteLocalEpisodeReaderTests.moc"
