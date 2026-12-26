#include <QElapsedTimer>
#include <QtTest>

#include "../../src/application/library/LocalMediaResolver.h"

namespace {
LocalFileRecognition Recognized(const QString &title, const std::optional<int> episode = 1) {
    LocalFileRecognition recognition;
    recognition.state = LocalRecognitionState::Recognized;
    recognition.mediaKind = LocalMediaKind::Anime;
    recognition.extractedTitle = title;
    recognition.episode = episode;
    return recognition;
}

LocalFileRecognition WithoutNumber(const QString &title) {
    LocalFileRecognition recognition;
    recognition.extractedTitle = title;
    recognition.missingEpisode = true;
    return recognition;
}

Media CatalogMedia(const int id, const QString &name, const int episodes = 0) {
    Media media;
    media.Id = id;
    media.Name = name;
    media.TotalChapters = episodes;
    return media;
}
}

class LocalMediaResolverTests final : public QObject {
    Q_OBJECT

private slots:
    void matchesPrimaryTitle();
    void matchesEnglishAndOriginalTitles_data();
    void matchesEnglishAndOriginalTitles();
    void matchesAlternativeTitle();
    void matchesPersistedSynonym();
    void matchesEitherOfTwoTitles_data();
    void matchesEitherOfTwoTitles();
    void twoTitlesOfDifferentMediaAreAmbiguous();
    void dashedTitlesNeedTwoNamesOfTheSameMedia_data();
    void dashedTitlesNeedTwoNamesOfTheSameMedia();
    void normalizesCaseWhitespaceAndEquivalentSeparators();
    void returnsUnrecognizedForUnknownTitle();
    void doesNotUseFuzzyMatching();
    void returnsAmbiguousForMultipleCatalogMatches();
    void animeFileIgnoresMangaAndNovelWithSameTitle();
    void twoAnimeWithSameTitleStayAmbiguous();
    void doesNotTreatMultipleVariantsOfOneMediaAsAmbiguous();
    void ignoresPunctuationWhenMatchingEnglishName();
    void ignoresPunctuationWhenExtractedTitleIsDotted();
    void ignoresPunctuationWhenMatchingAlternativeName();
    void treatsColonAndSpaceAsEquivalent();
    void returnsAmbiguousWhenPunctuationOnlyDistinguishesMedia();
    void dropsApostrophesInsteadOfSplittingWords();
    void stillMatchesNonLatinTitles();
    void rejectsInvalidEpisode_data();
    void rejectsInvalidEpisode();
    void indexedResolveMatchesCatalogResolveForEveryFixtureTitle_data();
    void indexedResolveMatchesCatalogResolveForEveryFixtureTitle();
    void indexCountsOneMediaOnceEvenWhenSeveralNamesCollapseToTheSameTitle();
    void indexedResolveOfLargeCatalogStaysFast();
    void folderAssociationWinsOverTitleMatch();
    void folderMatchRequiresFolderBoundary();
    void deepestFolderWins();
    void folderMatchIgnoresSeparatorStyleAndCaseOnWindows();
    void folderMatchWithoutValidEpisodeIsAmbiguous();
    void unrelatedFolderFallsBackToTitleMatching();
    void season3MatchesOrdinalSeasonMedia();
    void season3WithoutSeasonMediaIsAmbiguousNeverSeasonOne();
    void season2MatchesSecondSeasonMedia();
    void seasonKeysCoverCommonSeasonSuffixes_data();
    void seasonKeysCoverCommonSeasonSuffixes();
    void season1AndMissingSeasonKeepPlainTitleBehaviour();
    void extractedTitleAlreadyContainingSeasonStillMatches();
    void ordinalSuffixHandlesTeens();
    void firstSeasonKeyWithExactlyOneMatchWins();
    void aKeyWithSeveralMatchesIsAmbiguous();
    void romanNumeralSeasonKeysMatch();
    void folderRuleRescuesSubtitleOnlySequel();
    void aoNoHakoSeason2FileInsideFolderResolvesToFolderMedia();
    void aoNoHakoSeason2WithoutFolderMatchesSeasonMedia();
    void seasonZeroFileIsNotAssociatedByTitle();
    void seasonZeroFileInsideTheMediaFolderKeepsTheFolder();
    void fileWithoutNumberMatchesASingleEpisodeMedia();
    void fileWithoutNumberInsideTheFolderOfASingleEpisodeMediaMatchesIt();
    void fileWithoutNumberIsNeverAssociatedWithASeries();
    void fileWithoutNumberMatchingTwoMoviesIsAmbiguous();
    void numberedMatchKeepsTheRecognizedEpisode();
    void numberedPartOfAMovieNeverMatchesThePlainTitle_data();
    void numberedPartOfAMovieNeverMatchesThePlainTitle();
    void numberedPartOfAMovieMatchesItsOwnEntry();
    void subfolderOfAMovieOnlyAcceptsTheMovieTitle();
    void yearAfterAMovieTitleIsIgnoredOnlyWhenTheFullTitleIsUnknown();
};

void LocalMediaResolverTests::matchesPrimaryTitle() {
    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Frieren")),
        {CatalogMedia(10, QStringLiteral("Frieren"))});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 10);
    QVERIFY(match.diagnostic.isEmpty());
}

void LocalMediaResolverTests::matchesEnglishAndOriginalTitles_data() {
    QTest::addColumn<QString>("title");

    QTest::newRow("english") << QStringLiteral("Frieren: Beyond Journey's End");
    QTest::newRow("original") << QStringLiteral("Sousou no Frieren");
}

void LocalMediaResolverTests::matchesEnglishAndOriginalTitles() {
    QFETCH(QString, title);
    auto media = CatalogMedia(20, QStringLiteral("Frieren"));
    media.EnglishName = QStringLiteral("Frieren: Beyond Journey's End");
    media.OriginalName = QStringLiteral("Sousou no Frieren");

    const auto match = LocalMediaResolver().resolve(Recognized(title), {media});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 20);
}

void LocalMediaResolverTests::matchesAlternativeTitle() {
    auto media = CatalogMedia(30, QStringLiteral("Kusuriya no Hitorigoto"));
    media.AlternativeNames = {QStringLiteral("The Apothecary Diaries")};

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("The Apothecary Diaries")), {media});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 30);
}

void LocalMediaResolverTests::matchesEitherOfTwoTitles_data() {
    QTest::addColumn<LocalFileRecognition>("file");
    QTest::addColumn<int>("mediaId");
    const auto later = [](const QString &title) {
        auto file = Recognized(title);
        file.season = 2;
        return file;
    };
    QTest::newRow("first") << Recognized(QStringLiteral("Ishuzoku Reviewers (Interspecies Reviewers)")) << 1;
    QTest::newRow("second") << Recognized(QStringLiteral("Unknown Name (Ishuzoku Reviewers)")) << 1;
    QTest::newRow("movie") << WithoutNumber(QStringLiteral("Kimi no Na wa (Your Name)")) << 2;
    QTest::newRow("whole title wins") << Recognized(QStringLiteral("Show (Other Name)")) << 4;
    // What is in the parentheses says it is another work.
    QTest::newRow("year") << Recognized(QStringLiteral("Show (2019)")) << 0;
    QTest::newRow("format") << Recognized(QStringLiteral("Show (TV)")) << 0;
    QTest::newRow("movie of a series") << Recognized(QStringLiteral("Show (The Movie)")) << 0;
    QTest::newRow("season") << Recognized(QStringLiteral("Show (Season Two)")) << 0;
    QTest::newRow("one word") << Recognized(QStringLiteral("Show (Shippuden)")) << 0;
    QTest::newRow("unknown later season") << later(QStringLiteral("Show (Some Name)")) << 0;
}

void LocalMediaResolverTests::matchesEitherOfTwoTitles() {
    QFETCH(LocalFileRecognition, file);
    QFETCH(int, mediaId);
    const QList catalog{CatalogMedia(1, QStringLiteral("Ishuzoku Reviewers"), 12),
                        CatalogMedia(2, QStringLiteral("Kimi no Na wa."), 1), CatalogMedia(3, QStringLiteral("Show"), 12),
                        CatalogMedia(4, QStringLiteral("Show: Other Name"), 12)};

    const auto match = LocalMediaResolver().resolve(file, catalog);

    QCOMPARE(match.mediaId, mediaId);
    QCOMPARE(match.state == LocalRecognitionState::Associated, mediaId > 0);
}

void LocalMediaResolverTests::dashedTitlesNeedTwoNamesOfTheSameMedia_data() {
    QTest::addColumn<LocalFileRecognition>("file");
    QTest::addColumn<int>("mediaId");
    QTest::newRow("three titles") << WithoutNumber(QStringLiteral("Weathering With You - Tenki no Ko - 天気の子")) << 1;
    QTest::newRow("two titles") << WithoutNumber(QStringLiteral("Tenki no Ko – Weathering With You")) << 1;
    QTest::newRow("one title unknown") << WithoutNumber(QStringLiteral("Weathering With You - Tenki no Ko - Other")) << 1;
    QTest::newRow("episode") << Recognized(QStringLiteral("Naruto - ナルト")) << 3;
    QTest::newRow("whole title wins") << WithoutNumber(QStringLiteral("Given Movie 2 - Hiiragi Mix")) << 2;
    // Only the series is known: the rest is the name of another work.
    QTest::newRow("sequel not in the list") << Recognized(QStringLiteral("Naruto - Shippuden")) << 0;
    QTest::newRow("same title twice") << Recognized(QStringLiteral("Naruto - Naruto")) << 0;
    QTest::newRow("hyphen inside a word") << Recognized(QStringLiteral("Naruto-ナルト-X")) << 0;
    QTest::newRow("different media") << Recognized(QStringLiteral("Naruto - ナルト - Bleach")) << 0;
}

void LocalMediaResolverTests::dashedTitlesNeedTwoNamesOfTheSameMedia() {
    QFETCH(LocalFileRecognition, file);
    QFETCH(int, mediaId);
    auto weathering = CatalogMedia(1, QStringLiteral("Tenki no Ko"), 1);
    weathering.EnglishName = QStringLiteral("Weathering With You");
    weathering.OriginalName = QStringLiteral("天気の子");
    auto naruto = CatalogMedia(3, QStringLiteral("Naruto"), 220);
    naruto.OriginalName = QStringLiteral("ナルト");
    const QList catalog{weathering, CatalogMedia(2, QStringLiteral("Given Movie 2: Hiiragi Mix"), 1), naruto,
                        CatalogMedia(4, QStringLiteral("Bleach"), 366)};

    QCOMPARE(LocalMediaResolver().resolve(file, catalog).mediaId, mediaId);
}

void LocalMediaResolverTests::twoTitlesOfDifferentMediaAreAmbiguous() {
    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("First Show (Second Show)")),
        {CatalogMedia(1, QStringLiteral("First Show")), CatalogMedia(2, QStringLiteral("Second Show"))});

    QCOMPARE(match.state, LocalRecognitionState::Ambiguous);
    QCOMPARE(match.mediaId, 0);
}

void LocalMediaResolverTests::matchesPersistedSynonym() {
    auto media = CatalogMedia(40, QStringLiteral("Boku no Hero Academia"));
    media.AlternativeNames = {
        QStringLiteral("My Hero Academia"),
        QStringLiteral("Academia de Herois")
    };

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Academia de Herois")), {media});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 40);
}

void LocalMediaResolverTests::normalizesCaseWhitespaceAndEquivalentSeparators() {
    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("  STEINS__GATE - ZERO  ")),
        {CatalogMedia(50, QStringLiteral("Steins.Gate: Zero"))});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 50);
}

void LocalMediaResolverTests::returnsUnrecognizedForUnknownTitle() {
    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Unknown Anime")),
        {CatalogMedia(60, QStringLiteral("Known Anime"))});

    QCOMPARE(match.state, LocalRecognitionState::Unrecognized);
    QCOMPARE(match.mediaId, 0);
    QVERIFY(!match.diagnostic.isEmpty());
}

void LocalMediaResolverTests::doesNotUseFuzzyMatching() {
    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Known Anime Extra")),
        {CatalogMedia(70, QStringLiteral("Known Anime"))});

    QCOMPARE(match.state, LocalRecognitionState::Unrecognized);
    QCOMPARE(match.mediaId, 0);
}

void LocalMediaResolverTests::returnsAmbiguousForMultipleCatalogMatches() {
    auto first = CatalogMedia(80, QStringLiteral("Shared Title"));
    auto second = CatalogMedia(81, QStringLiteral("Different Title"));
    second.AlternativeNames = {QStringLiteral("Shared_Title")};

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("shared-title")), {first, second});

    QCOMPARE(match.state, LocalRecognitionState::Ambiguous);
    QCOMPARE(match.mediaId, 0);
    QVERIFY(!match.diagnostic.isEmpty());
}

void LocalMediaResolverTests::doesNotTreatMultipleVariantsOfOneMediaAsAmbiguous() {
    auto media = CatalogMedia(90, QStringLiteral("Cowboy Bebop"));
    media.EnglishName = QStringLiteral("Cowboy-Bebop");
    media.AlternativeNames = {QStringLiteral("cowboy_bebop")};

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("COWBOY.BEBOP")), {media});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 90);
}

void LocalMediaResolverTests::rejectsInvalidEpisode_data() {
    QTest::addColumn<int>("episodeValue");
    QTest::addColumn<bool>("hasEpisode");

    QTest::newRow("missing") << 0 << false;
    QTest::newRow("zero") << 0 << true;
    QTest::newRow("negative") << -1 << true;
}

void LocalMediaResolverTests::rejectsInvalidEpisode() {
    QFETCH(int, episodeValue);
    QFETCH(bool, hasEpisode);
    const auto episode = hasEpisode ? std::optional<int>(episodeValue) : std::nullopt;

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Frieren"), episode),
        {CatalogMedia(110, QStringLiteral("Frieren"))});

    QCOMPARE(match.state, LocalRecognitionState::Ambiguous);
    QCOMPARE(match.mediaId, 0);
    QVERIFY(!match.diagnostic.isEmpty());
}

void LocalMediaResolverTests::animeFileIgnoresMangaAndNovelWithSameTitle() {
    Media anime = CatalogMedia(191656, QStringLiteral("Seitokai ni mo Ana wa Aru!"));
    anime.Type = MediaType::Anime;
    Media manga = CatalogMedia(147863, QStringLiteral("Seitokai ni mo Ana wa Aru!"));
    manga.Type = MediaType::Manga;
    Media novel = CatalogMedia(150000, QStringLiteral("Seitokai ni mo Ana wa Aru!"));
    novel.Type = MediaType::Novel;

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Seitokai ni mo Ana wa Aru!")), {manga, anime, novel});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 191656);
}

void LocalMediaResolverTests::twoAnimeWithSameTitleStayAmbiguous() {
    Media first = CatalogMedia(1, QStringLiteral("Show"));
    first.Type = MediaType::Anime;
    Media second = CatalogMedia(2, QStringLiteral("Show"));
    second.Type = MediaType::Anime;

    const auto match = LocalMediaResolver().resolve(Recognized(QStringLiteral("Show")), {first, second});

    QCOMPARE(match.state, LocalRecognitionState::Ambiguous);
}

void LocalMediaResolverTests::ignoresPunctuationWhenMatchingEnglishName() {
    Media media = CatalogMedia(191656, QStringLiteral("Seitokai ni mo Ana wa Aru!"));
    media.EnglishName = QStringLiteral("Even the Student Council Has Its Holes!");

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Even the Student Council Has Its Holes")), {media});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 191656);
}

void LocalMediaResolverTests::ignoresPunctuationWhenExtractedTitleIsDotted() {
    Media media = CatalogMedia(191656, QStringLiteral("Seitokai ni mo Ana wa Aru!"));
    media.EnglishName = QStringLiteral("Even the Student Council Has Its Holes!");

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Even.the.Student.Council.Has.Its.Holes")), {media});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 191656);
}

void LocalMediaResolverTests::ignoresPunctuationWhenMatchingAlternativeName() {
    Media media = CatalogMedia(12, QStringLiteral("Primary"));
    media.AlternativeNames = {QStringLiteral("Mob Psycho 100: “II” (Season 2) & Co.!?")};

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Mob Psycho 100 II Season 2 Co")), {media});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 12);
}

void LocalMediaResolverTests::treatsColonAndSpaceAsEquivalent() {
    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Re:Zero kara Hajimeru Isekai Seikatsu")),
        {CatalogMedia(31, QStringLiteral("Re Zero kara Hajimeru Isekai Seikatsu"))});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 31);
}

void LocalMediaResolverTests::returnsAmbiguousWhenPunctuationOnlyDistinguishesMedia() {
    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Title")),
        {CatalogMedia(1, QStringLiteral("Title!")), CatalogMedia(2, QStringLiteral("Title?"))});

    QCOMPARE(match.state, LocalRecognitionState::Ambiguous);
    QCOMPARE(match.mediaId, 0);
}

void LocalMediaResolverTests::dropsApostrophesInsteadOfSplittingWords() {
    const QList<Media> catalog{CatalogMedia(61, QStringLiteral("Frieren's Journey")),
                               CatalogMedia(62, QStringLiteral("JoJo’s Bizarre Adventure"))};
    for (const auto &title : {QStringLiteral("Frierens Journey"), QStringLiteral("Frieren’s Journey"),
                              QStringLiteral("Frierenʼs Journey"), QStringLiteral("Frieren＇s Journey"),
                              QStringLiteral("Frieren's Journey")}) {
        const auto match = LocalMediaResolver().resolve(Recognized(title), catalog);
        QCOMPARE(match.state, LocalRecognitionState::Associated);
        QCOMPARE(match.mediaId, 61);
    }
    const auto jojo = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("JoJos.Bizarre.Adventure")), catalog);
    QCOMPARE(jojo.state, LocalRecognitionState::Associated);
    QCOMPARE(jojo.mediaId, 62);
}

void LocalMediaResolverTests::stillMatchesNonLatinTitles() {
    const auto japanese = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("葬送のフリーレン")),
        {CatalogMedia(41, QStringLiteral("葬送のフリーレン"))});
    QCOMPARE(japanese.state, LocalRecognitionState::Associated);
    QCOMPARE(japanese.mediaId, 41);

    const auto thai = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("ซันเดอร์")),
        {CatalogMedia(42, QStringLiteral("ซันเดอร์"))});
    QCOMPARE(thai.state, LocalRecognitionState::Associated);
    QCOMPARE(thai.mediaId, 42);
}

namespace {
QList<Media> FixtureCatalog() {
    Media frieren = CatalogMedia(1, QStringLiteral("Sousou no Frieren"));
    frieren.EnglishName = QStringLiteral("Frieren: Beyond Journey's End");
    frieren.OriginalName = QStringLiteral("葬送のフリーレン");
    frieren.AlternativeNames = {QStringLiteral("Frieren at the Funeral")};
    Media jojoA = CatalogMedia(2, QStringLiteral("JoJo's Bizarre Adventure"));
    Media jojoB = CatalogMedia(3, QStringLiteral("JoJos Bizarre Adventure"));
    Media variants = CatalogMedia(4, QStringLiteral("Re:Zero"));
    variants.EnglishName = QStringLiteral("Re Zero");
    variants.AlternativeNames = {QStringLiteral("re-zero"), QStringLiteral("   ")};
    return {frieren, jojoA, jojoB, variants, CatalogMedia(5, QStringLiteral("!!!"))};
}
}

void LocalMediaResolverTests::indexedResolveMatchesCatalogResolveForEveryFixtureTitle_data() {
    QTest::addColumn<QString>("title");
    QTest::newRow("primary") << "sousou no frieren";
    QTest::newRow("english apostrophe") << "Frieren Beyond Journeys End";
    QTest::newRow("original") << "葬送のフリーレン";
    QTest::newRow("alternative") << "Frieren.at.the.Funeral";
    QTest::newRow("ambiguous after apostrophe removal") << "jojos bizarre adventure";
    QTest::newRow("one media many names") << "RE ZERO";
    QTest::newRow("punctuation only") << "!!!";
    QTest::newRow("unknown") << "Something Else";
    QTest::newRow("blank") << "   ";
}

void LocalMediaResolverTests::indexedResolveMatchesCatalogResolveForEveryFixtureTitle() {
    QFETCH(QString, title);
    const auto catalog = FixtureCatalog();
    const LocalMediaCatalogIndex index(catalog);

    const auto expected = LocalMediaResolver().resolve(Recognized(title), catalog);
    const auto actual = LocalMediaResolver().resolve(Recognized(title), index);

    QCOMPARE(actual.state, expected.state);
    QCOMPARE(actual.mediaId, expected.mediaId);
    QCOMPARE(actual.diagnostic, expected.diagnostic);
}

void LocalMediaResolverTests::indexCountsOneMediaOnceEvenWhenSeveralNamesCollapseToTheSameTitle() {
    const LocalMediaCatalogIndex index(FixtureCatalog());

    QCOMPARE(index.find(QStringLiteral("re zero")), QList<int>({4}));
    QCOMPARE(index.find(QStringLiteral("jojos bizarre adventure")), QList<int>({2, 3}));
    QVERIFY(index.find(QStringLiteral("missing")).isEmpty());
}

void LocalMediaResolverTests::indexedResolveOfLargeCatalogStaysFast() {
    QList<Media> catalog;
    for (int id = 1; id <= 2000; ++id) {
        auto media = CatalogMedia(id, QStringLiteral("Anime Title %1").arg(id));
        media.EnglishName = QStringLiteral("English Title %1").arg(id);
        media.OriginalName = QStringLiteral("Original Title %1").arg(id);
        media.AlternativeNames = {QStringLiteral("Alias %1 A").arg(id), QStringLiteral("Alias %1 B").arg(id)};
        catalog.append(media);
    }
    QElapsedTimer timer;
    timer.start();
    const LocalMediaCatalogIndex index(catalog);
    const LocalMediaResolver resolver;
    int associated = 0;
    for (int file = 0; file < 650; ++file) {
        const auto match = resolver.resolve(Recognized(QStringLiteral("anime title %1").arg(file * 3 % 2000 + 1)), index);
        if (match.state == LocalRecognitionState::Associated) ++associated;
    }

    QCOMPARE(associated, 650);
    // The quadratic implementation needs minutes for this size; a generous bound keeps this stable.
    QVERIFY2(timer.elapsed() < 10000, qPrintable(QStringLiteral("took %1 ms").arg(timer.elapsed())));
}

namespace {
LocalFileRecognition WithSeason(const QString &title, const int season, const std::optional<int> episode = 1) {
    auto recognition = Recognized(title, episode);
    recognition.season = season;
    return recognition;
}

QList<Media> KusuriyaCatalog() {
    return {CatalogMedia(99026, QStringLiteral("Kusuriya no Hitorigoto")),
            CatalogMedia(161645, QStringLiteral("Kusuriya no Hitorigoto")),
            CatalogMedia(176301, QStringLiteral("Kusuriya no Hitorigoto 2nd Season")),
            CatalogMedia(195516, QStringLiteral("Kusuriya no Hitorigoto 3rd Season"))};
}

QList<Media> KusuriyaCatalogWithFolders() {
    auto catalog = KusuriyaCatalog();
    catalog[1].LocalPath = QStringLiteral("Q:\\Animes\\Kusuriya no Hitorigoto");
    catalog[3].LocalPath = QStringLiteral("Q:\\Animes\\Kusuriya no Hitorigoto 3rd Season");
    return catalog;
}
const QString KusuriyaFile = QStringLiteral(
    "Q:\\Animes\\Kusuriya no Hitorigoto 3rd Season\\[Erai-raws] Kusuriya no Hitorigoto 3rd Season - 01 [1080p].mkv");
}

void LocalMediaResolverTests::folderAssociationWinsOverTitleMatch() {
    const LocalMediaCatalogIndex index(KusuriyaCatalogWithFolders());
    auto recognition = Recognized(QStringLiteral("Kusuriya no Hitorigoto"), 1);
    recognition.season = 3;

    const auto match = LocalMediaResolver().resolve(recognition, index, KusuriyaFile);

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 195516);
}

void LocalMediaResolverTests::folderMatchRequiresFolderBoundary() {
    Media foo = CatalogMedia(1, QStringLiteral("Foo"));
    foo.LocalPath = QStringLiteral("Q:/Animes/Foo");
    const LocalMediaCatalogIndex index({foo, CatalogMedia(2, QStringLiteral("Other"))});

    const auto sibling = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Other")), index, QStringLiteral("Q:/Animes/Foo 2/Other - 01.mkv"));
    const auto inside = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Other")), index, QStringLiteral("Q:/Animes/Foo/Other - 01.mkv"));

    QCOMPARE(sibling.mediaId, 2);
    QCOMPARE(inside.mediaId, 1);
}

void LocalMediaResolverTests::deepestFolderWins() {
    Media parent = CatalogMedia(1, QStringLiteral("Parent"));
    parent.LocalPath = QStringLiteral("Q:/Animes");
    Media child = CatalogMedia(2, QStringLiteral("Child"));
    child.LocalPath = QStringLiteral("Q:/Animes/Child");
    const LocalMediaCatalogIndex index({parent, child});

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Parent")), index, QStringLiteral("Q:/Animes/Child/Season 1/Parent - 01.mkv"));

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 2);
}

void LocalMediaResolverTests::folderMatchIgnoresSeparatorStyleAndCaseOnWindows() {
#ifdef Q_OS_WIN
    Media media = CatalogMedia(7, QStringLiteral("Anything"));
    media.LocalPath = QStringLiteral("q:\\ANIMES\\Show\\");
    const LocalMediaCatalogIndex index({media});

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Unrelated")), index, QStringLiteral("Q:/Animes/show/Episode - 01.mkv"));

    QCOMPARE(match.mediaId, 7);
#else
    QSKIP("Case-insensitive folder comparison applies to Windows only.");
#endif
}

void LocalMediaResolverTests::folderMatchWithoutValidEpisodeIsAmbiguous() {
    Media media = CatalogMedia(7, QStringLiteral("Show"));
    media.LocalPath = QStringLiteral("Q:/Animes/Show");
    const LocalMediaCatalogIndex index({media});

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Show"), std::nullopt), index, QStringLiteral("Q:/Animes/Show/extras.mkv"));

    QCOMPARE(match.state, LocalRecognitionState::Ambiguous);
    QVERIFY(!match.diagnostic.isEmpty());
}

void LocalMediaResolverTests::unrelatedFolderFallsBackToTitleMatching() {
    Media show = CatalogMedia(7, QStringLiteral("Show"));
    show.LocalPath = QStringLiteral("Q:/Animes/Show");
    const LocalMediaCatalogIndex index({show, CatalogMedia(8, QStringLiteral("Other"))});

    const auto match = LocalMediaResolver().resolve(
        Recognized(QStringLiteral("Other")), index, QStringLiteral("Q:/Animes/Elsewhere/Other - 01.mkv"));

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 8);
}

void LocalMediaResolverTests::season3MatchesOrdinalSeasonMedia() {
    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Kusuriya no Hitorigoto"), 3), KusuriyaCatalog());

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 195516);
}

void LocalMediaResolverTests::season3WithoutSeasonMediaIsAmbiguousNeverSeasonOne() {
    const auto full = KusuriyaCatalog();
    const QList<Media> catalog{full.at(0), full.at(1), full.at(2)};

    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Kusuriya no Hitorigoto"), 3), catalog);

    QCOMPARE(match.state, LocalRecognitionState::Ambiguous);
    QCOMPARE(match.mediaId, 0);
    QCOMPARE(match.diagnostic, QStringLiteral("No catalog media matches the extracted title for season 3."));
}

void LocalMediaResolverTests::season2MatchesSecondSeasonMedia() {
    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Kusuriya no Hitorigoto"), 2), KusuriyaCatalog());

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 176301);
}

void LocalMediaResolverTests::seasonKeysCoverCommonSeasonSuffixes_data() {
    QTest::addColumn<QString>("catalogName");
    QTest::newRow("season n") << "Show Season 4";
    QTest::newRow("bare number") << "Show 4";
    QTest::newRow("s n") << "Show S4";
    QTest::newRow("part n") << "Show Part 4";
    QTest::newRow("ordinal") << "Show 4th Season";
}

void LocalMediaResolverTests::seasonKeysCoverCommonSeasonSuffixes() {
    QFETCH(QString, catalogName);
    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Show"), 4),
        {CatalogMedia(1, QStringLiteral("Show")), CatalogMedia(2, catalogName)});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 2);
}

void LocalMediaResolverTests::season1AndMissingSeasonKeepPlainTitleBehaviour() {
    const QList<Media> catalog{CatalogMedia(1, QStringLiteral("Show")),
                               CatalogMedia(2, QStringLiteral("Show 2nd Season"))};

    const auto missing = LocalMediaResolver().resolve(Recognized(QStringLiteral("Show")), catalog);
    const auto first = LocalMediaResolver().resolve(WithSeason(QStringLiteral("Show"), 1), catalog);

    QCOMPARE(missing.mediaId, 1);
    QCOMPARE(first.mediaId, 1);
    QCOMPARE(first.state, LocalRecognitionState::Associated);
}

void LocalMediaResolverTests::extractedTitleAlreadyContainingSeasonStillMatches() {
    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Kusuriya no Hitorigoto 3rd Season"), 3), KusuriyaCatalog());

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 195516);
}

void LocalMediaResolverTests::ordinalSuffixHandlesTeens() {
    const QList<QPair<int, QString>> cases{{11, QStringLiteral("Show 11th Season")},
                                           {12, QStringLiteral("Show 12th Season")},
                                           {13, QStringLiteral("Show 13th Season")},
                                           {21, QStringLiteral("Show 21st Season")},
                                           {22, QStringLiteral("Show 22nd Season")},
                                           {23, QStringLiteral("Show 23rd Season")}};
    for (const auto &entry : cases) {
        const auto match = LocalMediaResolver().resolve(
            WithSeason(QStringLiteral("Show"), entry.first),
            {CatalogMedia(1, QStringLiteral("Show")), CatalogMedia(2, entry.second)});
        QCOMPARE(match.mediaId, 2);
    }
}

void LocalMediaResolverTests::firstSeasonKeyWithExactlyOneMatchWins() {
    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Show"), 2),
        {CatalogMedia(1, QStringLiteral("Show")), CatalogMedia(2, QStringLiteral("Show 2")),
         CatalogMedia(3, QStringLiteral("Show 2nd Season"))});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 3);
}

void LocalMediaResolverTests::aKeyWithSeveralMatchesIsAmbiguous() {
    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Show"), 2),
        {CatalogMedia(1, QStringLiteral("Show 2nd Season")), CatalogMedia(2, QStringLiteral("Show 2nd Season")),
         CatalogMedia(3, QStringLiteral("Show 2"))});

    QCOMPARE(match.state, LocalRecognitionState::Ambiguous);
    QCOMPARE(match.mediaId, 0);
}

void LocalMediaResolverTests::romanNumeralSeasonKeysMatch() {
    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Overlord"), 3),
        {CatalogMedia(1, QStringLiteral("Overlord")), CatalogMedia(2, QStringLiteral("Overlord III"))});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 2);
    const auto second = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Overlord"), 2),
        {CatalogMedia(1, QStringLiteral("Overlord")), CatalogMedia(5, QStringLiteral("Overlord II"))});
    QCOMPARE(second.mediaId, 5);
}

void LocalMediaResolverTests::folderRuleRescuesSubtitleOnlySequel() {
    Media sequel = CatalogMedia(2, QStringLiteral("Dr. Stone New World"));
    sequel.LocalPath = QStringLiteral("Q:/Animes/Dr Stone New World");
    const LocalMediaCatalogIndex index({CatalogMedia(1, QStringLiteral("Dr. Stone")), sequel});

    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Dr. Stone"), 3), index,
        QStringLiteral("Q:/Animes/Dr Stone New World/[Group] Dr. Stone S3 - 01.mkv"));

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 2);
}

void LocalMediaResolverTests::aoNoHakoSeason2FileInsideFolderResolvesToFolderMedia() {
    auto first = CatalogMedia(132182, QStringLiteral("Ao no Hako"));
    auto other = CatalogMedia(170942, QStringLiteral("Ao no Hako"));
    auto sequel = CatalogMedia(189123, QStringLiteral("Ao no Hako Season 2"));
    sequel.AlternativeNames = {QStringLiteral("Ao no Hako 2nd Season")};
    sequel.LocalPath = QStringLiteral("Q:\\Animes\\Ao no Hako Season 2");
    const LocalMediaCatalogIndex index({first, other, sequel});

    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Ao no Hako"), 2, 1), index,
        QStringLiteral("Q:\\Animes\\Ao no Hako Season 2\\[Erai-raws] Ao no Hako Season 2 - 01 [1080p].mkv"));

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 189123);
}

void LocalMediaResolverTests::aoNoHakoSeason2WithoutFolderMatchesSeasonMedia() {
    auto sequel = CatalogMedia(189123, QStringLiteral("Ao no Hako Season 2"));
    sequel.AlternativeNames = {QStringLiteral("Ao no Hako 2nd Season")};

    const auto match = LocalMediaResolver().resolve(
        WithSeason(QStringLiteral("Ao no Hako"), 2, 1),
        {CatalogMedia(132182, QStringLiteral("Ao no Hako")), CatalogMedia(170942, QStringLiteral("Ao no Hako")), sequel});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 189123);
}

void LocalMediaResolverTests::seasonZeroFileIsNotAssociatedByTitle() {
    auto special = Recognized(QStringLiteral("Show"), 5);
    special.season = 0;

    const auto match = LocalMediaResolver().resolve(special, {CatalogMedia(1, QStringLiteral("Show"))});

    QCOMPARE(match.state, LocalRecognitionState::Ambiguous);
    QCOMPARE(match.mediaId, 0);
    QVERIFY(!match.diagnostic.isEmpty());
}

void LocalMediaResolverTests::seasonZeroFileInsideTheMediaFolderKeepsTheFolder() {
    auto special = Recognized(QStringLiteral("Show"), 2);
    special.season = 0;
    Media ova = CatalogMedia(9, QStringLiteral("Show OVA"));
    ova.LocalPath = QStringLiteral("Q:/Animes/Show OVA");

    const auto match = LocalMediaResolver().resolve(special, LocalMediaCatalogIndex({ova}),
                                                    QStringLiteral("Q:/Animes/Show OVA/Show S00E02.mkv"));

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 9);
}

void LocalMediaResolverTests::fileWithoutNumberMatchesASingleEpisodeMedia() {
    const auto match = LocalMediaResolver().resolve(WithoutNumber(QStringLiteral("Your Name")),
                                                    {CatalogMedia(1, QStringLiteral("Your Name"), 12),
                                                     CatalogMedia(2, QStringLiteral("Your Name"), 1)});

    QCOMPARE(match.state, LocalRecognitionState::Associated);
    QCOMPARE(match.mediaId, 2);
    QCOMPARE(match.episode, std::optional<int>(1));
}

void LocalMediaResolverTests::fileWithoutNumberInsideTheFolderOfASingleEpisodeMediaMatchesIt() {
    auto film = CatalogMedia(2, QStringLiteral("Your Name"), 1);
    film.LocalPath = QStringLiteral("Q:/Films/Your Name");

    const auto match = LocalMediaResolver().resolve(WithoutNumber(QStringLiteral("Other title")),
                                                    LocalMediaCatalogIndex({film}),
                                                    QStringLiteral("Q:/Films/Your Name/movie.mkv"));

    QCOMPARE(match.mediaId, 2);
    QCOMPARE(match.episode, std::optional<int>(1));
}

void LocalMediaResolverTests::fileWithoutNumberIsNeverAssociatedWithASeries() {
    auto show = CatalogMedia(1, QStringLiteral("Show"), 12);
    show.LocalPath = QStringLiteral("Q:/Animes/Show");
    const LocalMediaCatalogIndex index({show});

    const auto byTitle = LocalMediaResolver().resolve(WithoutNumber(QStringLiteral("Show")), index);
    const auto byFolder = LocalMediaResolver().resolve(WithoutNumber(QStringLiteral("Show")), index,
                                                       QStringLiteral("Q:/Animes/Show/Show.mkv"));

    QCOMPARE(byTitle.mediaId, 0);
    QCOMPARE(byFolder.mediaId, 0);
    QVERIFY(!byTitle.episode.has_value());
}

void LocalMediaResolverTests::fileWithoutNumberMatchingTwoMoviesIsAmbiguous() {
    const auto match = LocalMediaResolver().resolve(WithoutNumber(QStringLiteral("Film")),
                                                    {CatalogMedia(1, QStringLiteral("Film"), 1),
                                                     CatalogMedia(2, QStringLiteral("Film"), 1)});

    QCOMPARE(match.state, LocalRecognitionState::Ambiguous);
    QCOMPARE(match.mediaId, 0);
}

void LocalMediaResolverTests::numberedMatchKeepsTheRecognizedEpisode() {
    const auto match = LocalMediaResolver().resolve(Recognized(QStringLiteral("Show"), 7),
                                                    {CatalogMedia(1, QStringLiteral("Show"))});

    QCOMPARE(match.episode, std::optional<int>(7));
}

void LocalMediaResolverTests::numberedPartOfAMovieNeverMatchesThePlainTitle_data() {
    QTest::addColumn<int>("part");
    QTest::newRow("part 1") << 1;
    QTest::newRow("part 2") << 2;
}

void LocalMediaResolverTests::numberedPartOfAMovieNeverMatchesThePlainTitle() {
    QFETCH(int, part);
    auto recognition = WithoutNumber(QStringLiteral("Cencoroll"));
    recognition.season = part;
    auto film = CatalogMedia(1, QStringLiteral("Cencoroll"), 1);
    film.LocalPath = QStringLiteral("Q:/Films/Cencoroll");
    const LocalMediaCatalogIndex index({film});

    QCOMPARE(LocalMediaResolver().resolve(recognition, index).mediaId, 0);
    const auto inFolder = LocalMediaResolver().resolve(recognition, index,
                                                       QStringLiteral("Q:/Films/Cencoroll/Cencoroll Part.mkv"));
    QCOMPARE(inFolder.state, LocalRecognitionState::Ambiguous);
    QCOMPARE(inFolder.mediaId, 0);
}

void LocalMediaResolverTests::numberedPartOfAMovieMatchesItsOwnEntry() {
    auto recognition = WithoutNumber(QStringLiteral("Girls und Panzer das Finale"));
    recognition.season = 2;

    const auto match = LocalMediaResolver().resolve(
        recognition, {CatalogMedia(1, QStringLiteral("Girls und Panzer das Finale"), 1),
                      CatalogMedia(2, QStringLiteral("Girls und Panzer das Finale Part 2"), 1)});

    QCOMPARE(match.mediaId, 2);
    QCOMPARE(match.episode, std::optional<int>(1));
}

void LocalMediaResolverTests::subfolderOfAMovieOnlyAcceptsTheMovieTitle() {
    auto film = CatalogMedia(1, QStringLiteral("Paprika"), 1);
    film.LocalPath = QStringLiteral("Q:/Films/Paprika");
    const LocalMediaCatalogIndex index({film});

    const auto extra = LocalMediaResolver().resolve(WithoutNumber(QStringLiteral("Interview")), index,
                                                    QStringLiteral("Q:/Films/Paprika/Extras/Interview.mkv"));
    const auto movie = LocalMediaResolver().resolve(WithoutNumber(QStringLiteral("Paprika")), index,
                                                    QStringLiteral("Q:/Films/Paprika/BD/Paprika.mkv"));

    QCOMPARE(extra.state, LocalRecognitionState::Ambiguous);
    QCOMPARE(movie.mediaId, 1);
}

void LocalMediaResolverTests::yearAfterAMovieTitleIsIgnoredOnlyWhenTheFullTitleIsUnknown() {
    const QList<Media> catalog{CatalogMedia(1, QStringLiteral("Akira"), 1), CatalogMedia(2, QStringLiteral("Runner"), 1),
                               CatalogMedia(3, QStringLiteral("Runner 2049"), 1)};

    QCOMPARE(LocalMediaResolver().resolve(WithoutNumber(QStringLiteral("Akira 1988")), catalog).mediaId, 1);
    QCOMPARE(LocalMediaResolver().resolve(WithoutNumber(QStringLiteral("Runner 2049")), catalog).mediaId, 3);
}

QTEST_MAIN(LocalMediaResolverTests)
#include "LocalMediaResolverTests.moc"
