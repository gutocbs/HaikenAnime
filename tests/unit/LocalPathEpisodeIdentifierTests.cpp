#include <QtTest>

#include "../../src/application/recognition/LocalPathEpisodeIdentifier.h"
#include "../../src/infrastructure/library/AnitomyLocalFileRecognizer.h"

namespace {
const auto LibraryFile = QStringLiteral("Q:/Animes/One Piece/06.mkv");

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
    bool readAll(QList<Media> &result, QString &error) override {
        if (fail) error = QStringLiteral("locked");
        result = fail ? QList<Media>() : media;
        return !fail;
    }
    QList<Media> media;
    bool fail = false;
};

Media Anime(const int id, const QString &name, const int episodes) {
    Media media;
    media.Id = id;
    media.Name = name;
    media.Type = MediaType::Anime;
    media.TotalChapters = episodes;
    return media;
}
}

class LocalPathEpisodeIdentifierTests final : public QObject {
    Q_OBJECT

private slots:
    void libraryAssociationWins();
    void fileNameIsComparedWithTheCatalog_data();
    void fileNameIsComparedWithTheCatalog();
    void unreadableCatalogIdentifiesNothing();
};

void LocalPathEpisodeIdentifierTests::libraryAssociationWins() {
    FakeLibrary library;
    FakeCatalog catalog;
    const AnitomyLocalFileRecognizer recognizer;

    const auto candidate = LocalPathEpisodeIdentifier(library, recognizer, catalog).Identify(LibraryFile);

    QVERIFY(candidate);
    QCOMPARE(candidate->mediaId(), std::optional(21));
    QCOMPARE(candidate->episode(), std::optional(6));
    QCOMPARE(candidate->confidence(), 1.0);
}

void LocalPathEpisodeIdentifierTests::fileNameIsComparedWithTheCatalog_data() {
    QTest::addColumn<QString>("path");
    QTest::addColumn<int>("mediaId");
    QTest::addColumn<int>("episode");
    QTest::newRow("episode") << QStringLiteral("D:/Downloads/[Group] Futari Solo Camp - 07 [1080p].mkv") << 185965 << 7;
    QTest::newRow("movie") << QStringLiteral("D:/Downloads/[Group] Akira [1080p].mkv") << 47 << 1;
    QTest::newRow("unknown title") << QStringLiteral("D:/Downloads/Other Show - 07.mkv") << 0 << 0;
    QTest::newRow("personal video") << QStringLiteral("D:/Videos/Ferias na praia.mp4") << 0 << 0;
    QTest::newRow("trailer") << QStringLiteral("D:/Downloads/Akira Trailer.mkv") << 0 << 0;
}

void LocalPathEpisodeIdentifierTests::fileNameIsComparedWithTheCatalog() {
    QFETCH(QString, path);
    QFETCH(int, mediaId);
    QFETCH(int, episode);
    FakeLibrary library;
    // A library that cannot be read is not the end: the name still identifies the file.
    library.fail = true;
    FakeCatalog catalog;
    catalog.media = {Anime(185965, QStringLiteral("Futari Solo Camp"), 24), Anime(47, QStringLiteral("Akira"), 1)};
    const AnitomyLocalFileRecognizer recognizer;

    const auto candidate = LocalPathEpisodeIdentifier(library, recognizer, catalog).Identify(path);

    QCOMPARE(candidate.has_value(), mediaId > 0);
    if (!candidate) return;
    QCOMPARE(candidate->mediaId(), std::optional(mediaId));
    QCOMPARE(candidate->episode(), std::optional(episode));
}

void LocalPathEpisodeIdentifierTests::unreadableCatalogIdentifiesNothing() {
    FakeLibrary library;
    FakeCatalog catalog;
    catalog.fail = true;
    const AnitomyLocalFileRecognizer recognizer;

    QVERIFY(!LocalPathEpisodeIdentifier(library, recognizer, catalog).Identify(QStringLiteral("D:/Akira.mkv")));
}

QTEST_GUILESS_MAIN(LocalPathEpisodeIdentifierTests)
#include "LocalPathEpisodeIdentifierTests.moc"
