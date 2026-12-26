#include <QtTest>

#include "../../src/application/library/LocalMediaCatalogIndex.h"
#include "../../src/infrastructure/library/AnitomyLocalFileRecognizer.h"

class AnitomyLocalFileRecognizerTests final : public QObject {
    Q_OBJECT

private slots:
    void recognizesTitleEpisodeAndSeason();
    void recognizesDottedReleaseNameWithPunctuationFreeTitle();
    void rejectsMissingTitleOrEpisode();
    void rejectsRangesAndMultipleEpisodes();
    void keepsSeasonMarkerOutOfEpisodeRangeCheck();
    void recoversEpisodeWithVersionSuffix();
    void recoversSeasonAndEpisodeFromSxxExx();
    void recoversSeasonFromPart();
    void keepsOrdinalSeasonHandledByAnitomy();
    void doesNotTakeYearAsFallbackEpisode();
    void neverOverridesValidAnitomyEpisode();
    void recoversEpisodeFromDashWhenAnitomyMissesIt();
    void recoversEpisodeFromEpisodeKeywordWhenAnitomyMissesIt();
    void doesNotAcceptFallbackEpisodeFromUnparseableBatch();
    void movieFileReportsOnlyTheMissingEpisode();
    void numberedRangesAndExtrasAreNotMovies_data();
    void numberedRangesAndExtrasAreNotMovies();
    void extraWordsInsideOtherWordsAreStillMovies();
};

void AnitomyLocalFileRecognizerTests::keepsSeasonMarkerOutOfEpisodeRangeCheck() {
    AnitomyLocalFileRecognizer recognizer;
    const auto result = recognizer.recognize(QStringLiteral(
        "[Erai-raws] Ao no Hako Season 2 - 01 [1080p NF WEB-DL AVC EAC3][MultiSub][54AB16DB].mkv"));
    QCOMPARE(result.state, LocalRecognitionState::Recognized);
    QCOMPARE(result.extractedTitle, QStringLiteral("Ao no Hako"));
    QCOMPARE(result.season, std::optional<int>(2));
    QCOMPARE(result.episode, std::optional<int>(1));
}

void AnitomyLocalFileRecognizerTests::recoversEpisodeWithVersionSuffix() {
    AnitomyLocalFileRecognizer recognizer;
    const auto result = recognizer.recognize(QStringLiteral(
        "[Erai-raws] Ao no Hako Season 2 - 12v2 [1080p][54AB16DB].mkv"));
    QCOMPARE(result.state, LocalRecognitionState::Recognized);
    QCOMPARE(result.extractedTitle, QStringLiteral("Ao no Hako"));
    QCOMPARE(result.season, std::optional<int>(2));
    QCOMPARE(result.episode, std::optional<int>(12));
}

void AnitomyLocalFileRecognizerTests::recoversSeasonAndEpisodeFromSxxExx() {
    AnitomyLocalFileRecognizer recognizer;
    const auto result = recognizer.recognize(QStringLiteral("Show.S02E05.1080p.mkv"));
    QCOMPARE(result.state, LocalRecognitionState::Recognized);
    QCOMPARE(result.season, std::optional<int>(2));
    QCOMPARE(result.episode, std::optional<int>(5));
}

void AnitomyLocalFileRecognizerTests::recoversSeasonFromPart() {
    AnitomyLocalFileRecognizer recognizer;
    const auto result = recognizer.recognize(QStringLiteral("Show Part 2 - 03.mkv"));
    QCOMPARE(result.state, LocalRecognitionState::Recognized);
    QCOMPARE(result.extractedTitle, QStringLiteral("Show"));
    QCOMPARE(result.season, std::optional<int>(2));
    QCOMPARE(result.episode, std::optional<int>(3));
}

void AnitomyLocalFileRecognizerTests::keepsOrdinalSeasonHandledByAnitomy() {
    AnitomyLocalFileRecognizer recognizer;
    const auto result = recognizer.recognize(QStringLiteral(
        "[Erai-raws] Kusuriya no Hitorigoto 3rd Season - 01 [1080p].mkv"));
    QCOMPARE(result.state, LocalRecognitionState::Recognized);
    QCOMPARE(result.extractedTitle, QStringLiteral("Kusuriya no Hitorigoto"));
    QCOMPARE(result.season, std::optional<int>(3));
    QCOMPARE(result.episode, std::optional<int>(1));
}

void AnitomyLocalFileRecognizerTests::doesNotTakeYearAsFallbackEpisode() {
    AnitomyLocalFileRecognizer recognizer;
    const auto result = recognizer.recognize(QStringLiteral("Movie Title - 2024 [1080p].mkv"));
    QVERIFY(result.state != LocalRecognitionState::Recognized);
    QVERIFY(!result.episode.has_value());
}

void AnitomyLocalFileRecognizerTests::neverOverridesValidAnitomyEpisode() {
    AnitomyLocalFileRecognizer recognizer;
    const auto result = recognizer.recognize(QStringLiteral("[Group] Frieren - 07 [1080p].mkv"));
    QCOMPARE(result.state, LocalRecognitionState::Recognized);
    QCOMPARE(result.episode, std::optional<int>(7));
    QVERIFY(!result.season.has_value());
}

void AnitomyLocalFileRecognizerTests::recognizesTitleEpisodeAndSeason() {
    AnitomyLocalFileRecognizer recognizer;
    const auto result = recognizer.recognize(QStringLiteral("[Group] Frieren - 01 [1080p].mkv"));
    QCOMPARE(result.state, LocalRecognitionState::Recognized);
    QCOMPARE(result.mediaKind, LocalMediaKind::Anime);
    QCOMPARE(result.extractedTitle, QStringLiteral("Frieren"));
    QCOMPARE(result.episode, std::optional<int>(1));
    QVERIFY(!result.season.has_value());
}

void AnitomyLocalFileRecognizerTests::recognizesDottedReleaseNameWithPunctuationFreeTitle() {
    AnitomyLocalFileRecognizer recognizer;
    const auto result = recognizer.recognize(QStringLiteral(
        "Even.the.Student.Council.Has.Its.Holes.S01E01.1080p.UNCENSORED.ADN.WEB-DL.JPN.AAC2.0.H.264.MSubs-ToonsHub.mkv"));
    QCOMPARE(result.state, LocalRecognitionState::Recognized);
    QCOMPARE(result.extractedTitle, QStringLiteral("Even the Student Council Has Its Holes"));
    QCOMPARE(result.season, std::optional<int>(1));
    QCOMPARE(result.episode, std::optional<int>(1));
}

void AnitomyLocalFileRecognizerTests::rejectsMissingTitleOrEpisode() {
    AnitomyLocalFileRecognizer recognizer;
    const auto missingEpisode = recognizer.recognize(QStringLiteral("[Group] Frieren [1080p].mkv"));
    QCOMPARE(missingEpisode.state, LocalRecognitionState::Unrecognized);
    QVERIFY(!missingEpisode.diagnostic.isEmpty());

    const auto missingTitle = recognizer.recognize(QStringLiteral("[Group] - 01 [1080p].mkv"));
    QCOMPARE(missingTitle.state, LocalRecognitionState::Unrecognized);
    QVERIFY(!missingTitle.diagnostic.isEmpty());
}

void AnitomyLocalFileRecognizerTests::rejectsRangesAndMultipleEpisodes() {
    AnitomyLocalFileRecognizer recognizer;
    const auto range = recognizer.recognize(QStringLiteral("[Group] Frieren - 01-02 [1080p].mkv"));
    QCOMPARE(range.state, LocalRecognitionState::Ambiguous);
    QVERIFY(!range.episode.has_value());

    const auto multiple = recognizer.recognize(QStringLiteral("[Group] Frieren - 01, 02 [1080p].mkv"));
    QCOMPARE(multiple.state, LocalRecognitionState::Ambiguous);
    QVERIFY(!multiple.episode.has_value());
}

void AnitomyLocalFileRecognizerTests::recoversEpisodeFromDashWhenAnitomyMissesIt() {
    AnitomyLocalFileRecognizer recognizer;
    const auto result = recognizer.recognize(QStringLiteral("Show -05.mkv"));
    QCOMPARE(result.state, LocalRecognitionState::Recognized);
    QCOMPARE(result.episode, std::optional<int>(5));
    QCOMPARE(result.diagnostic, QStringLiteral("season/episode from fallback"));
}

void AnitomyLocalFileRecognizerTests::recoversEpisodeFromEpisodeKeywordWhenAnitomyMissesIt() {
    AnitomyLocalFileRecognizer recognizer;
    for (const auto &name : {QStringLiteral("Show-E05.mkv"), QStringLiteral("Show-Episode05.mkv")}) {
        const auto result = recognizer.recognize(name);
        QCOMPARE(result.state, LocalRecognitionState::Recognized);
        QCOMPARE(result.episode, std::optional<int>(5));
        QCOMPARE(result.diagnostic, QStringLiteral("season/episode from fallback"));
    }
}

void AnitomyLocalFileRecognizerTests::doesNotAcceptFallbackEpisodeFromUnparseableBatch() {
    AnitomyLocalFileRecognizer recognizer;
    for (const auto &name : {QStringLiteral("Show-EP01-12.mkv"), QStringLiteral("Show-EP05-EP06.mkv")}) {
        const auto result = recognizer.recognize(name);
        QVERIFY2(result.state != LocalRecognitionState::Recognized, qPrintable(name));
        QVERIFY(!result.episode.has_value());
    }
}

void AnitomyLocalFileRecognizerTests::movieFileReportsOnlyTheMissingEpisode() {
    const auto result = AnitomyLocalFileRecognizer().recognize(QStringLiteral("[Group] Kimi no Na wa. [1080p].mkv"));

    QVERIFY(result.missingEpisode);
    QCOMPARE(LocalMediaCatalogIndex::NormalizeTitle(result.extractedTitle), QStringLiteral("kimi no na wa"));
    QVERIFY(!result.episode.has_value());
    QCOMPARE(result.state, LocalRecognitionState::Unrecognized);
}

void AnitomyLocalFileRecognizerTests::numberedRangesAndExtrasAreNotMovies_data() {
    QTest::addColumn<QString>("fileName");
    for (const auto *name : {"[Group] Frieren - 01 [1080p].mkv", "[Group] Frieren - 01-02 [1080p].mkv",
                             "[Group] Frieren - 13.5 [1080p].mkv", "[Group] Frieren NCOP [1080p].mkv",
                             "[Group] Frieren NCED1 [1080p].mkv", "[Group] Frieren OP [1080p].mkv",
                             "[Group] Frieren ED2 [1080p].mkv", "[Group] Frieren Opening [1080p].mkv",
                             "[Group] Frieren Ending [1080p].mkv", "[Group] Frieren PV [1080p].mkv",
                             "[Group] Frieren Preview [1080p].mkv", "Frieren_Trailer.mkv",
                             "[Group] Frieren [Menu][1080p].mkv", "Akira [Sample].mkv", "sample.mkv",
                             "[Grp] Akira [Extras].mkv", "Akira - Making of.mkv", "Akira.Making.Of.mkv",
                             "Behind the Scenes.mkv", "Akira Interviews.mkv", "Akira Teaser.mkv", "Akira Promo.mkv",
                             "Akira CM.mkv", "Akira Featurette.mkv", "Akira Deleted Scenes.mkv",
                             "Akira Audio Commentary.mkv", "Akira CD1.mkv", "Akira CD2.mkv", "Akira Disc 2.mkv"}) {
        QTest::newRow(name) << QString::fromLatin1(name);
    }
}

void AnitomyLocalFileRecognizerTests::numberedRangesAndExtrasAreNotMovies() {
    QFETCH(QString, fileName);

    QVERIFY(!AnitomyLocalFileRecognizer().recognize(fileName).missingEpisode);
}

void AnitomyLocalFileRecognizerTests::extraWordsInsideOtherWordsAreStillMovies() {
    for (const auto &name : {QStringLiteral("[Group] Redline [1080p].mkv"), QStringLiteral("[Group] Opus [1080p].mkv"),
                             QStringLiteral("[Group] Promare [1080p].mkv")}) {
        QVERIFY2(AnitomyLocalFileRecognizer().recognize(name).missingEpisode, qPrintable(name));
    }
}

QTEST_MAIN(AnitomyLocalFileRecognizerTests)
#include "AnitomyLocalFileRecognizerTests.moc"
