#include <QtTest>

#include "../../src/application/recognition/EpisodeRecognitionService.h"
#include "../../src/application/recognition/LocalPathEpisodeIdentifier.h"
#include "../../src/infrastructure/library/AnitomyLocalFileRecognizer.h"

namespace {
const auto LibraryFile = QStringLiteral("Q:/Animes/One Piece/06.mkv");
const auto Reviewers = QStringLiteral("Q:/Animes/[Judas] Ishuzoku Reviewers (Interspecies Reviewers) - 01 "
                                      "[UNCENSORED 1080p][HEVC x265 10bit][Eng-Subs].mkv");

class FakeLibrary final : public ILocalEpisodeReader {
public:
    bool readNextEpisode(int, int, LocalEpisode &, QString &) override { return false; }
    bool readAvailableEpisodeCount(int, int &, QString &) override { return false; }
    bool FindByPath(const QString &path, LocalEpisode &episode, QString &error) override {
        if (fail) error = QStringLiteral("locked");
        if (fail || path != LibraryFile) return false;
        episode = {.mediaId = 21, .episode = 6, .path = path};
        return true;
    }
    bool fail = false;
};

class FakeCatalog final : public IMediaReader {
public:
    bool readAll(QList<Media> &result, QString &) override {
        result = media;
        return true;
    }
    QList<Media> media;
};

Media Anime(const int id, const QString &name, const int episodes) {
    Media media;
    media.Id = id;
    media.Name = name;
    media.Type = MediaType::Anime;
    media.TotalChapters = episodes;
    return media;
}

EpisodeCandidate Identify(const QString &path, FakeLibrary library = {}, QStringList *warnings = nullptr) {
    const AnitomyLocalFileRecognizer recognizer;
    return LocalPathEpisodeIdentifier(library, recognizer, [warnings](const QString &line) {
        if (warnings) warnings->append(line);
    }).Identify(path);
}
}

class LocalPathEpisodeIdentifierTests final : public QObject {
    Q_OBJECT

private slots:
    void libraryAssociationWins();
    void unreadableLibraryStillUsesTheName();
    void fileOutsideTheLibraryIsNotAFailure();
    void everyFileHasATitle_data();
    void everyFileHasATitle();
    void catalogAssociatesTheName_data();
    void catalogAssociatesTheName();
};

void LocalPathEpisodeIdentifierTests::libraryAssociationWins() {
    const auto candidate = Identify(LibraryFile);

    QCOMPARE(candidate.mediaId(), std::optional(21));
    QCOMPARE(candidate.episode(), std::optional(6));
    QCOMPARE(candidate.confidence(), 1.0);
}

void LocalPathEpisodeIdentifierTests::unreadableLibraryStillUsesTheName() {
    FakeLibrary library;
    library.fail = true;

    QStringList warnings;

    QCOMPARE(Identify(Reviewers, library, &warnings).episode(), std::optional(1));
    QCOMPARE(warnings, QStringList{QStringLiteral("The local library could not be read: locked")});
}

void LocalPathEpisodeIdentifierTests::fileOutsideTheLibraryIsNotAFailure() {
    QStringList warnings;
    (void)Identify(Reviewers, {}, &warnings);

    QVERIFY(warnings.isEmpty());
}

void LocalPathEpisodeIdentifierTests::everyFileHasATitle_data() {
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("title");
    QTest::addColumn<int>("episode");
    QTest::newRow("episode") << Reviewers << QStringLiteral("Ishuzoku Reviewers (Interspecies Reviewers)") << 1;
    QTest::newRow("no number") << QStringLiteral("D:/Videos/Ferias na praia.mp4") << QStringLiteral("Ferias na praia") << 0;
    QTest::newRow("several episodes") << QStringLiteral("D:/Show - 01-02.mkv") << QStringLiteral("Show - 01-02") << 0;
    QTest::newRow("episode zero") << QStringLiteral("D:/Show - 00.mkv") << QStringLiteral("Show - 00") << 0;
    QTest::newRow("only a number") << QStringLiteral("D:/01.mkv") << QStringLiteral("01") << 0;
    QTest::newRow("no name") << QStringLiteral("D:/.mkv") << QStringLiteral(".mkv") << 0;
}

void LocalPathEpisodeIdentifierTests::everyFileHasATitle() {
    QFETCH(QString, path);
    QFETCH(QString, title);
    QFETCH(int, episode);

    const auto candidate = Identify(path);

    QCOMPARE(candidate.title(), title);
    QCOMPARE(candidate.episode().value_or(0), episode);
    QVERIFY(!candidate.mediaId());
}

void LocalPathEpisodeIdentifierTests::catalogAssociatesTheName_data() {
    QTest::addColumn<QString>("path");
    QTest::addColumn<int>("mediaId");
    QTest::newRow("episode") << Reviewers << 110270;
    QTest::newRow("movie") << QStringLiteral("D:/Downloads/[Group] Akira [1080p].mkv") << 47;
    QTest::newRow("movie with two titles") << QStringLiteral("D:/Downloads/Akira (Neo Tokyo) [1080p].mkv") << 47;
    QTest::newRow("movie with three titles")
        << QStringLiteral("D:/Downloads/Weathering With You - Tenki no Ko - 天気の子.mkv") << 106286;
    // Watching these must not complete the movie.
    QTest::newRow("trailer") << QStringLiteral("D:/Downloads/Akira Trailer.mkv") << 0;
    QTest::newRow("part of a movie") << QStringLiteral("D:/Downloads/Akira Part 2.mkv") << 0;
    QTest::newRow("opening") << QStringLiteral("D:/Downloads/Akira - NCOP.mkv") << 0;
}

void LocalPathEpisodeIdentifierTests::catalogAssociatesTheName() {
    QFETCH(QString, path);
    QFETCH(int, mediaId);
    FakeCatalog catalog;
    catalog.media = {Anime(110270, QStringLiteral("Ishuzoku Reviewers"), 12), Anime(47, QStringLiteral("Akira"), 1),
                     Anime(106286, QStringLiteral("Tenki no Ko"), 1)};
    catalog.media.last().EnglishName = QStringLiteral("Weathering With You");
    catalog.media.last().OriginalName = QStringLiteral("天気の子");

    const auto resolved = CatalogEpisodeCandidateResolver(catalog).resolve(Identify(path));

    QCOMPARE(resolved.mediaId().value_or(0), mediaId);
}

QTEST_GUILESS_MAIN(LocalPathEpisodeIdentifierTests)
#include "LocalPathEpisodeIdentifierTests.moc"
