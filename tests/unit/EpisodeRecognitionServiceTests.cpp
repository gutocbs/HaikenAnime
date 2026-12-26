#include <QtTest>

#include "../../src/application/recognition/EpisodeRecognitionService.h"
#include "PluginTestSupport.h"
#include "RecognitionTestSupport.h"

namespace {
const QDateTime Start(QDate(2026, 10, 17), QTime(20, 0), QTimeZone::UTC);

class ScriptedPlugin final : public FakePlugin {
public:
    using FakePlugin::FakePlugin;
    void Observe(IPlaybackObserver &value) override { observer = &value; }
    void Stop() override { ++stops; }

    void play(const QString &key, const EpisodeCandidate &candidate, const int seconds, const QString &user = QStringLiteral("1")) {
        const auto id = PlaybackSessionId::create(Id(), key).value();
        observer->onSessionStarted({.id = id, .userId = user, .deviceId = QStringLiteral("tv"), .startedAt = Start},
                                   candidate);
        for (int second = 10; second <= seconds; second += 10) {
            observer->onSessionUpdated(id, {.position = std::chrono::seconds(second), .observedAt = Start.addSecs(second)});
        }
    }
    void close(const QString &key) {
        observer->onSessionStopped(PlaybackSessionId::create(Id(), key).value(), StopReason::Closed);
    }

    IPlaybackObserver *observer = nullptr;
    int stops = 0;
};

class FakeLibrary final : public IMediaReader {
public:
    bool readAll(QList<Media> &media, QString &error) override {
        ++reads;
        if (fail) {
            error = QStringLiteral("database is locked");
            return false;
        }
        error.clear();
        media = items;
        return true;
    }
    QList<Media> items;
    int reads = 0;
    bool fail = false;
};

class TitleResolver final : public IEpisodeCandidateResolver {
public:
    EpisodeCandidate resolve(const EpisodeCandidate &candidate) override {
        if (candidate.mediaId() || candidate.title() != QStringLiteral("One Piece")) return candidate;
        return EpisodeCandidate::create({.title = candidate.title(), .mediaId = 21, .season = candidate.season(),
                                         .episode = candidate.episode(), .confidence = candidate.confidence()}).value();
    }
};

class MemoryHistory final : public IRecognitionHistoryRepository {
public:
    bool insert(RecognitionRecord &record, QString &error) override {
        error.clear();
        for (const auto &stored : records) {
            if (stored.deduplicationKey() == record.deduplicationKey()) return false;
        }
        record.assignId(records.size() + 1);
        records.append(record);
        return true;
    }
    bool update(const RecognitionRecord &record, QString &error) override {
        error.clear();
        for (auto &stored : records) {
            if (stored.id() == record.id()) stored = record;
        }
        return true;
    }
    bool find(const RecognitionHistoryQuery &query, QList<RecognitionRecord> &found, QString &error) override {
        error.clear();
        found.clear();
        for (const auto &record : records) {
            if (query.recordId && record.id() != *query.recordId) continue;
            if (!query.deduplicationKey.isEmpty() && record.deduplicationKey() != query.deduplicationKey) continue;
            found.append(record);
        }
        return true;
    }
    bool hasQueuedProgress(const QueuedProgress &, bool &found, QString &error) override {
        error.clear();
        found = true;
        return true;
    }
    bool remove(const qint64 recordId, const std::optional<QueuedProgress> &, QString &error) override {
        error.clear();
        return records.removeIf([recordId](const RecognitionRecord &record) { return record.id() == recordId; }) > 0;
    }
    QList<RecognitionRecord> records;
};

class RecordingProgress final : public IRecognitionProgressWriter {
public:
    bool apply(const Media &, const Media &updated, QString &error) override {
        if (fail) {
            error = QStringLiteral("outbox unavailable");
            return false;
        }
        applied.append(updated.ConsumedChapters);
        return true;
    }
    QList<int> applied;
    bool fail = false;
};

EpisodeCandidate onePiece(const int episode, const std::optional<int> mediaId = std::nullopt,
                          const double confidence = 0.9) {
    return EpisodeCandidate::create(QStringLiteral("One Piece"), mediaId, 1, episode, confidence).value();
}

Media libraryEntry(const int consumed) {
    Media media;
    media.Id = 21;
    media.Name = QStringLiteral("One Piece");
    media.ConsumedChapters = consumed;
    media.TotalChapters = 0;
    media.ListStatus = UserListStatus::Current;
    return media;
}

Media anime(const int id, const QString &name, const int episodes) {
    Media media;
    media.Id = id;
    media.Name = name;
    media.Type = MediaType::Anime;
    media.TotalChapters = episodes;
    return media;
}

EpisodeCandidate unnumbered(EpisodeCandidateData data) {
    data.confidence = 0.9;
    return EpisodeCandidate::create(std::move(data)).value();
}
}

class EpisodeRecognitionServiceTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void startObservesEveryRegisteredPlugin();
    void unseenEpisodeAfterThresholdIsMarkedWatchedOnce();
    void alreadyWatchedEpisodeIsRecordedWithoutProgress();
    void lowConfidenceCandidateIsRecordedAsUncertain();
    void duplicateSessionNeverAppliesProgressTwice();
    void closingBeforeThresholdLeavesNoRecord();
    void outboxFailureKeepsRecordCorrectable();
    void configuredPolicyChangesThreshold();
    void stopStopsPluginsAndIgnoresLateEvents();
    void catalogResolverMatchesTitleToMedia();
    void startedSessionsAppearWithResolvedCandidate();
    void detailsChangesReachRegistry();
    void stoppedSessionLeavesRegistry();
    void stopClearsActiveSessions();
    void playbackStateReachesRegistry();
    void catalogResolverKeepsUnknownTitlesUnresolved();
    void catalogResolverIgnoresMangaWithSameTitle();
    void catalogResolverReadsTheLibraryOnceForManySessions();
    void catalogResolverRereadsAfterInvalidate();
    void catalogResolverRetriesAfterAReadFailure();
    void seasonZeroEpisodeNeverAdvancesTheSeries();
    void movieMatchesTheSingleEpisodeMediaWithItsTitle();
    void movieIsNeverAssociatedWithASeries();
    void eitherOfTwoTitlesIsMatchedForEveryPlugin_data();
    void eitherOfTwoTitlesIsMatchedForEveryPlugin();
    void specificTitlesWinInOrderOverTheSeriesTitle();
    void specialWithoutOwnEntryIsAssociatedWithTheSeriesWithoutNumber();
    void labelledSpecialNeverBecomesTheOnlyEpisodeByTheSeriesTitle();
    void twoSingleEpisodeMediaWithTheSameTitleStayUnassociated();
    void singleEpisodeMangaIsNotAMovie();
    void seasonZeroBecomesASpecialOfTheSeries();
    void seasonZeroEpisodeWithItsOwnEntryMatchesIt();
    void knownMediaReportsWhetherItHasASingleEpisode();
    void numberedEpisodeOfASingleEpisodeMediaIsFlagged();
    void movieClosedWithoutDurationIsRecordedWithoutProgress();
    void durationReportedDuringPlaybackCompletesTheMovie();
    void seasonTitleEqualToTheSeriesTitleDoesNotBypassTheLabelRule();
    void failedLibraryReadIsLogged();
    void failedLibraryReadKeepsAFirstEpisodeUnderTheMovieRule();
    void catalogResolverLogsTheChosenMedia();

private:
    std::unique_ptr<EpisodeRecognitionService> makeService(RecognitionPolicy policy = RecognitionPolicy());

    std::unique_ptr<PluginRegistry> registry;
    ScriptedPlugin *plex = nullptr;
    ScriptedPlugin *mpv = nullptr;
    FakeLibrary library;
    TitleResolver resolver;
    MemoryHistory historyRepository;
    RecordingProgress progress;
    std::unique_ptr<LibraryProgressReader> progressReader;
    std::unique_ptr<ProgressDecisionService> decisions;
    std::unique_ptr<RecognitionHistoryService> history;
};

void EpisodeRecognitionServiceTests::init() {
    registry = std::make_unique<PluginRegistry>();
    auto plexPlugin = std::make_unique<ScriptedPlugin>(QStringLiteral("plex"));
    auto mpvPlugin = std::make_unique<ScriptedPlugin>(QStringLiteral("mpv"));
    plex = plexPlugin.get();
    mpv = mpvPlugin.get();
    registry->registerPlugin(std::move(mpvPlugin));
    registry->registerPlugin(std::move(plexPlugin));
    library = FakeLibrary();
    library.items = {libraryEntry(5)};
    historyRepository = MemoryHistory();
    progress = RecordingProgress();
    progressReader = std::make_unique<LibraryProgressReader>(library);
    decisions = std::make_unique<ProgressDecisionService>(*progressReader, RecognitionPolicy());
    history = std::make_unique<RecognitionHistoryService>(historyRepository, progress, [] { return Start; });
}

std::unique_ptr<EpisodeRecognitionService> EpisodeRecognitionServiceTests::makeService(const RecognitionPolicy policy) {
    return std::make_unique<EpisodeRecognitionService>(*registry, resolver, *decisions, *history, policy);
}

void EpisodeRecognitionServiceTests::startObservesEveryRegisteredPlugin() {
    auto service = makeService();

    service->start();

    QVERIFY(service->isRunning());
    QCOMPARE(plex->observer, service.get());
    QCOMPARE(mpv->observer, service.get());
}

void EpisodeRecognitionServiceTests::unseenEpisodeAfterThresholdIsMarkedWatchedOnce() {
    auto service = makeService();
    service->start();

    plex->play(QStringLiteral("srv:12"), onePiece(6), 300);
    plex->close(QStringLiteral("srv:12"));

    QCOMPARE(progress.applied, QList<int>({6}));
    QCOMPARE(historyRepository.records.size(), 1);
    QCOMPARE(historyRepository.records.first().status(), RecognitionStatus::MarkedWatched);
    QCOMPARE(historyRepository.records.first().candidate().mediaId(), std::optional<int>(21));
    QCOMPARE(historyRepository.records.first().userId(), QStringLiteral("1"));
}

void EpisodeRecognitionServiceTests::alreadyWatchedEpisodeIsRecordedWithoutProgress() {
    auto service = makeService();
    service->start();

    plex->play(QStringLiteral("srv:12"), onePiece(4), 200);

    QVERIFY(progress.applied.isEmpty());
    QCOMPARE(historyRepository.records.first().status(), RecognitionStatus::AlreadyWatched);
}

void EpisodeRecognitionServiceTests::lowConfidenceCandidateIsRecordedAsUncertain() {
    auto service = makeService();
    service->start();

    plex->play(QStringLiteral("srv:12"), onePiece(6, std::nullopt, 0.3), 200);

    QVERIFY(progress.applied.isEmpty());
    QCOMPARE(historyRepository.records.first().status(), RecognitionStatus::Uncertain);
    QCOMPARE(historyRepository.records.first().diagnostic(), QStringLiteral("low-confidence"));
}

void EpisodeRecognitionServiceTests::duplicateSessionNeverAppliesProgressTwice() {
    auto service = makeService();
    service->start();

    plex->play(QStringLiteral("srv:12"), onePiece(6), 300);
    plex->close(QStringLiteral("srv:12"));
    plex->play(QStringLiteral("srv:12"), onePiece(6), 300);

    QCOMPARE(progress.applied, QList<int>({6}));
    QCOMPARE(historyRepository.records.size(), 1);
}

void EpisodeRecognitionServiceTests::closingBeforeThresholdLeavesNoRecord() {
    auto service = makeService();
    service->start();

    mpv->play(QStringLiteral("pipe-1"), onePiece(6, 21, 1.0), 170);
    mpv->close(QStringLiteral("pipe-1"));

    QVERIFY(progress.applied.isEmpty());
    QVERIFY(historyRepository.records.isEmpty());
}

void EpisodeRecognitionServiceTests::outboxFailureKeepsRecordCorrectable() {
    progress.fail = true;
    QStringList diagnostics;
    EpisodeRecognitionService service(*registry, resolver, *decisions, *history, RecognitionPolicy(),
                                      [&diagnostics](const QString &message) { diagnostics.append(message); });
    service.start();

    plex->play(QStringLiteral("srv:12"), onePiece(6), 200);

    QCOMPARE(historyRepository.records.first().status(), RecognitionStatus::Uncertain);
    QCOMPARE(historyRepository.records.first().diagnostic(), QStringLiteral("progress-write-failed"));
    QCOMPARE(library.items.first().ConsumedChapters, 5);
}

void EpisodeRecognitionServiceTests::configuredPolicyChangesThreshold() {
    auto service = makeService(RecognitionPolicy::create(600).value());
    service->start();

    plex->play(QStringLiteral("srv:12"), onePiece(6), 300);
    QVERIFY(progress.applied.isEmpty());
    service->setPolicy(RecognitionPolicy::create(60).value());
    plex->play(QStringLiteral("srv:13"), onePiece(7), 60);

    QCOMPARE(progress.applied, QList<int>({7}));
}

void EpisodeRecognitionServiceTests::stopStopsPluginsAndIgnoresLateEvents() {
    auto service = makeService();
    service->start();

    service->stop();
    service->stop();
    plex->play(QStringLiteral("srv:12"), onePiece(6), 300);

    QCOMPARE(plex->stops, 1);
    QCOMPARE(mpv->stops, 1);
    QVERIFY(!service->isRunning());
    QVERIFY(historyRepository.records.isEmpty());
}

void EpisodeRecognitionServiceTests::catalogResolverMatchesTitleToMedia() {
    CatalogEpisodeCandidateResolver catalogResolver(library);

    const auto resolved = catalogResolver.resolve(onePiece(6));

    QCOMPARE(resolved.mediaId(), std::optional<int>(21));
    QCOMPARE(resolved.episode(), std::optional<int>(6));
}

void EpisodeRecognitionServiceTests::catalogResolverKeepsUnknownTitlesUnresolved() {
    CatalogEpisodeCandidateResolver catalogResolver(library);
    const auto unknown = EpisodeCandidate::create(QStringLiteral("Unknown Show"), std::nullopt, 1, 2, 0.9).value();

    const auto resolved = catalogResolver.resolve(unknown);

    QVERIFY(!resolved.mediaId().has_value());
    QCOMPARE(resolved.title(), QStringLiteral("Unknown Show"));
}

void EpisodeRecognitionServiceTests::startedSessionsAppearWithResolvedCandidate() {
    auto service = makeService();
    service->start();

    plex->play(QStringLiteral("srv:12"), onePiece(6), 10);

    const auto sessions = service->activeSessions().sessions();
    QCOMPARE(sessions.size(), 1);
    QCOMPARE(sessions.first().candidate.mediaId(), std::optional<int>(21));
    QCOMPARE(sessions.first().session.userId, QStringLiteral("1"));
}

void EpisodeRecognitionServiceTests::detailsChangesReachRegistry() {
    auto service = makeService();
    service->start();
    plex->play(QStringLiteral("srv:12"), onePiece(6), 10);

    plex->observer->onSessionDetailsChanged(PlaybackSessionId::create(QStringLiteral("plex"), QStringLiteral("srv:12")).value(),
                                            {.title = QStringLiteral("Romance Dawn")});

    QCOMPARE(service->activeSessions().sessions().first().session.details.title, QStringLiteral("Romance Dawn"));
}

void EpisodeRecognitionServiceTests::stoppedSessionLeavesRegistry() {
    auto service = makeService();
    service->start();
    plex->play(QStringLiteral("srv:12"), onePiece(6), 10);

    plex->close(QStringLiteral("srv:12"));

    QVERIFY(service->activeSessions().sessions().isEmpty());
}

void EpisodeRecognitionServiceTests::stopClearsActiveSessions() {
    auto service = makeService();
    service->start();
    plex->play(QStringLiteral("srv:12"), onePiece(6), 10);

    service->stop();
    plex->play(QStringLiteral("srv:13"), onePiece(7), 10);

    QVERIFY(service->activeSessions().sessions().isEmpty());
}

void EpisodeRecognitionServiceTests::playbackStateReachesRegistry() {
    auto service = makeService();
    service->start();
    plex->play(QStringLiteral("srv:12"), onePiece(6), 10);
    const auto id = PlaybackSessionId::create(QStringLiteral("plex"), QStringLiteral("srv:12")).value();

    plex->observer->onSessionUpdated(id, {.position = std::chrono::seconds(20), .state = PlaybackState::Paused,
                                          .observedAt = Start.addSecs(20)});

    QCOMPARE(service->activeSessions().sessions().first().state, PlaybackState::Paused);
}

void EpisodeRecognitionServiceTests::catalogResolverIgnoresMangaWithSameTitle() {
    Media anime;
    anime.Id = 191656;
    anime.Name = QStringLiteral("Seitokai ni mo Ana wa Aru!");
    anime.Type = MediaType::Anime;
    Media manga = anime;
    manga.Id = 147863;
    manga.Type = MediaType::Manga;
    library.items = {manga, anime};
    CatalogEpisodeCandidateResolver catalogResolver(library);
    const auto fromPlex = EpisodeCandidate::create(QStringLiteral("Seitokai ni mo Ana wa Aru!"), std::nullopt, 1, 1, 0.9).value();

    const auto resolved = catalogResolver.resolve(fromPlex);

    QCOMPARE(resolved.mediaId(), std::optional<int>(191656));
}

void EpisodeRecognitionServiceTests::catalogResolverReadsTheLibraryOnceForManySessions() {
    CatalogEpisodeCandidateResolver catalogResolver(library);
    library.reads = 0;

    (void)catalogResolver.resolve(onePiece(6));
    (void)catalogResolver.resolve(onePiece(7));

    QCOMPARE(library.reads, 1);
}

void EpisodeRecognitionServiceTests::catalogResolverRereadsAfterInvalidate() {
    CatalogEpisodeCandidateResolver catalogResolver(library);
    library.reads = 0;
    (void)catalogResolver.resolve(onePiece(6));

    catalogResolver.invalidate();
    (void)catalogResolver.resolve(onePiece(7));

    QCOMPARE(library.reads, 2);
}

void EpisodeRecognitionServiceTests::catalogResolverRetriesAfterAReadFailure() {
    CatalogEpisodeCandidateResolver catalogResolver(library);
    library.fail = true;
    (void)catalogResolver.resolve(onePiece(6));
    library.fail = false;

    const auto resolved = catalogResolver.resolve(onePiece(7));

    QCOMPARE(resolved.mediaId(), std::optional<int>(21));
}

void EpisodeRecognitionServiceTests::seasonZeroEpisodeNeverAdvancesTheSeries() {
    CatalogEpisodeCandidateResolver catalogResolver(library);
    EpisodeRecognitionService service(*registry, catalogResolver, *decisions, *history, RecognitionPolicy());
    service.start();
    const auto special = EpisodeCandidate::create(QStringLiteral("One Piece"), std::nullopt, 0, 9, 0.9).value();

    plex->play(QStringLiteral("srv:12"), special, 200);

    QVERIFY(progress.applied.isEmpty());
}

void EpisodeRecognitionServiceTests::movieMatchesTheSingleEpisodeMediaWithItsTitle() {
    library.items = {anime(1, QStringLiteral("Your Name"), 12), anime(2, QStringLiteral("Your Name"), 1)};
    CatalogEpisodeCandidateResolver catalogResolver(library);

    const auto resolved = catalogResolver.resolve(unnumbered({.title = QStringLiteral("Your Name"), .season = 3,
                                                              .isMovie = true}));

    QCOMPARE(resolved.mediaId(), std::optional<int>(2));
    QCOMPARE(resolved.episode(), std::optional<int>(1));
    QVERIFY(!resolved.season().has_value());
    QVERIFY(resolved.isSingleEpisode());
}

void EpisodeRecognitionServiceTests::eitherOfTwoTitlesIsMatchedForEveryPlugin_data() {
    QTest::addColumn<EpisodeCandidateData>("playing");
    QTest::addColumn<int>("mediaId");
    const auto series = QStringLiteral("Ishuzoku Reviewers (Interspecies Reviewers)");
    const auto movie = QStringLiteral("Kimi no Na wa (Your Name)");
    QTest::newRow("episode") << EpisodeCandidateData{.title = series, .episode = 1, .confidence = 1.0} << 1;
    QTest::newRow("movie") << EpisodeCandidateData{.title = movie, .isMovie = true, .confidence = 1.0} << 2;
    QTest::newRow("original title of a movie")
        << EpisodeCandidateData{.title = QStringLiteral("Film"), .specificTitles = {movie}, .isMovie = true, .confidence = 1.0} << 2;
    QTest::newRow("special of a series")
        << EpisodeCandidateData{.title = series, .specialLabel = QStringLiteral("13.5"), .confidence = 1.0} << 1;
    // The number says it is one of several specials, not the whole work.
    QTest::newRow("special of a movie")
        << EpisodeCandidateData{.title = movie, .specialLabel = QStringLiteral("SP1"), .specificTitles = {movie}, .isMovie = true, .confidence = 1.0} << 0;
    QTest::newRow("second title unknown")
        << EpisodeCandidateData{.title = QStringLiteral("Kimi no Na wa (Other Name)"), .isMovie = true, .confidence = 1.0} << 2;
    QTest::newRow("movie with dashed titles")
        << EpisodeCandidateData{.title = QStringLiteral("Weathering With You - Tenki no Ko - 天気の子"), .isMovie = true, .confidence = 1.0} << 4;
    QTest::newRow("dashed subtitle of an unknown movie")
        << EpisodeCandidateData{.title = QStringLiteral("Sky Castle - The Return"), .isMovie = true, .confidence = 1.0} << 0;
    QTest::newRow("different movies")
        << EpisodeCandidateData{.title = QStringLiteral("Kimi no Na wa (Sky Castle)"), .isMovie = true, .confidence = 1.0} << 0;
}

void EpisodeRecognitionServiceTests::eitherOfTwoTitlesIsMatchedForEveryPlugin() {
    QFETCH(EpisodeCandidateData, playing);
    QFETCH(int, mediaId);
    library.items = {anime(1, QStringLiteral("Ishuzoku Reviewers"), 12), anime(2, QStringLiteral("Kimi no Na wa."), 1),
                     anime(3, QStringLiteral("Sky Castle"), 1), anime(4, QStringLiteral("Tenki no Ko"), 1)};
    library.items.last().EnglishName = QStringLiteral("Weathering With You");
    library.items.last().OriginalName = QStringLiteral("天気の子");
    CatalogEpisodeCandidateResolver catalogResolver(library);

    QCOMPARE(catalogResolver.resolve(EpisodeCandidate::create(playing).value()).mediaId().value_or(0), mediaId);
}

void EpisodeRecognitionServiceTests::movieIsNeverAssociatedWithASeries() {
    library.items = {anime(1, QStringLiteral("Your Name"), 12), anime(2, QStringLiteral("Other"), 0)};
    QStringList log;
    CatalogEpisodeCandidateResolver catalogResolver(library, [&log](const QString &line) { log.append(line); });

    QVERIFY(!catalogResolver.resolve(unnumbered({.title = QStringLiteral("Your Name"), .isMovie = true})).mediaId());
    QVERIFY(!catalogResolver.resolve(unnumbered({.title = QStringLiteral("Other"), .isMovie = true})).mediaId());

    QCOMPARE(log.size(), 2);
}

void EpisodeRecognitionServiceTests::specificTitlesWinInOrderOverTheSeriesTitle() {
    library.items = {anime(1, QStringLiteral("Show"), 1), anime(2, QStringLiteral("Episode Title"), 1),
                     anime(3, QStringLiteral("Season Title"), 1)};
    CatalogEpisodeCandidateResolver catalogResolver(library);

    const auto bySeason = catalogResolver.resolve(unnumbered(
        {.title = QStringLiteral("Show"),
         .specificTitles = {QStringLiteral("Season Title"), QStringLiteral("Episode Title")}}));
    const auto byEpisode = catalogResolver.resolve(unnumbered(
        {.title = QStringLiteral("Show"), .specificTitles = {QStringLiteral("Unknown"), QStringLiteral("Episode Title")}}));

    QCOMPARE(bySeason.mediaId(), std::optional<int>(3));
    QCOMPARE(byEpisode.mediaId(), std::optional<int>(2));
}

void EpisodeRecognitionServiceTests::specialWithoutOwnEntryIsAssociatedWithTheSeriesWithoutNumber() {
    CatalogEpisodeCandidateResolver catalogResolver(library);

    const auto resolved = catalogResolver.resolve(unnumbered({.title = QStringLiteral("One Piece"), .season = 1,
                                                              .specialLabel = QStringLiteral("13.5"),
                                                              .specificTitles = {QStringLiteral("Recap")}}));

    QCOMPARE(resolved.mediaId(), std::optional<int>(21));
    QVERIFY(!resolved.episode().has_value());
    QCOMPARE(resolved.specialLabel(), QStringLiteral("13.5"));
    QVERIFY(!resolved.isSingleEpisode());
}

void EpisodeRecognitionServiceTests::labelledSpecialNeverBecomesTheOnlyEpisodeByTheSeriesTitle() {
    library.items = {anime(5, QStringLiteral("Show"), 1)};
    CatalogEpisodeCandidateResolver catalogResolver(library);

    const auto resolved = catalogResolver.resolve(unnumbered({.title = QStringLiteral("Show"),
                                                              .specialLabel = QStringLiteral("13.5")}));

    QVERIFY(!resolved.episode().has_value());
}

void EpisodeRecognitionServiceTests::twoSingleEpisodeMediaWithTheSameTitleStayUnassociated() {
    library.items = {anime(5, QStringLiteral("Recap"), 1), anime(6, QStringLiteral("Recap"), 1),
                     anime(7, QStringLiteral("Show"), 12)};
    CatalogEpisodeCandidateResolver catalogResolver(library);

    const auto resolved = catalogResolver.resolve(unnumbered({.title = QStringLiteral("Show"),
                                                              .specificTitles = {QStringLiteral("Recap")}}));

    QVERIFY(!resolved.mediaId().has_value());
}

void EpisodeRecognitionServiceTests::singleEpisodeMangaIsNotAMovie() {
    auto manga = anime(5, QStringLiteral("Your Name"), 1);
    manga.Type = MediaType::Manga;
    library.items = {manga};
    CatalogEpisodeCandidateResolver catalogResolver(library);

    QVERIFY(!catalogResolver.resolve(unnumbered({.title = QStringLiteral("Your Name"), .isMovie = true})).mediaId());
}

void EpisodeRecognitionServiceTests::seasonZeroBecomesASpecialOfTheSeries() {
    CatalogEpisodeCandidateResolver catalogResolver(library);

    const auto resolved = catalogResolver.resolve(
        EpisodeCandidate::create(QStringLiteral("One Piece"), std::nullopt, 0, 5, 0.9).value());

    QCOMPARE(resolved.mediaId(), std::optional<int>(21));
    QVERIFY(!resolved.episode().has_value());
    QCOMPARE(resolved.specialLabel(), QStringLiteral("5"));
}

void EpisodeRecognitionServiceTests::seasonZeroEpisodeWithItsOwnEntryMatchesIt() {
    library.items.append(anime(30, QStringLiteral("Film Red"), 1));
    CatalogEpisodeCandidateResolver catalogResolver(library);

    const auto resolved = catalogResolver.resolve(
        EpisodeCandidate::create({.title = QStringLiteral("One Piece"), .season = 0, .episode = 5,
                                  .specificTitles = {QStringLiteral("Film Red")}, .confidence = 0.9}).value());

    QCOMPARE(resolved.mediaId(), std::optional<int>(30));
    QCOMPARE(resolved.episode(), std::optional<int>(1));
}

void EpisodeRecognitionServiceTests::knownMediaReportsWhetherItHasASingleEpisode() {
    library.items = {anime(5, QStringLiteral("Film"), 1), anime(6, QStringLiteral("Show"), 12)};
    CatalogEpisodeCandidateResolver catalogResolver(library);
    const auto known = [](const int mediaId) {
        return EpisodeCandidate::create({}, mediaId, std::nullopt, 1, 1.0).value();
    };

    QVERIFY(catalogResolver.resolve(known(5)).isSingleEpisode());
    QVERIFY(!catalogResolver.resolve(known(6)).isSingleEpisode());
}

void EpisodeRecognitionServiceTests::numberedEpisodeOfASingleEpisodeMediaIsFlagged() {
    library.items = {anime(5, QStringLiteral("OVA"), 1)};
    CatalogEpisodeCandidateResolver catalogResolver(library);

    const auto resolved = catalogResolver.resolve(
        EpisodeCandidate::create(QStringLiteral("OVA"), std::nullopt, 1, 1, 0.9).value());

    QCOMPARE(resolved.mediaId(), std::optional<int>(5));
    QVERIFY(resolved.isSingleEpisode());
}

void EpisodeRecognitionServiceTests::movieClosedWithoutDurationIsRecordedWithoutProgress() {
    library.items = {anime(5, QStringLiteral("Film"), 1)};
    CatalogEpisodeCandidateResolver catalogResolver(library);
    EpisodeRecognitionService service(*registry, catalogResolver, *decisions, *history, RecognitionPolicy());
    service.start();

    plex->play(QStringLiteral("srv:12"), unnumbered({.title = QStringLiteral("Film"), .isMovie = true}), 200);
    plex->close(QStringLiteral("srv:12"));

    QVERIFY(progress.applied.isEmpty());
    QCOMPARE(historyRepository.records.size(), 1);
    QCOMPARE(historyRepository.records.first().diagnostic(), QStringLiteral("duration-unknown"));
}

void EpisodeRecognitionServiceTests::durationReportedDuringPlaybackCompletesTheMovie() {
    library.items = {anime(5, QStringLiteral("Film"), 1)};
    CatalogEpisodeCandidateResolver catalogResolver(library);
    EpisodeRecognitionService service(*registry, catalogResolver, *decisions, *history, RecognitionPolicy());
    service.start();
    plex->play(QStringLiteral("srv:12"), unnumbered({.title = QStringLiteral("Film"), .isMovie = true}), 200);
    const auto id = PlaybackSessionId::create(QStringLiteral("plex"), QStringLiteral("srv:12")).value();

    plex->observer->onSessionDetailsChanged(id, {.durationSeconds = 250});
    plex->observer->onSessionUpdated(id, {.position = std::chrono::seconds(210), .observedAt = Start.addSecs(210)});

    QCOMPARE(progress.applied, QList<int>({1}));
    QCOMPARE(historyRepository.records.first().status(), RecognitionStatus::MarkedWatched);
}

void EpisodeRecognitionServiceTests::seasonTitleEqualToTheSeriesTitleDoesNotBypassTheLabelRule() {
    library.items = {anime(5, QStringLiteral("Show"), 1)};
    CatalogEpisodeCandidateResolver catalogResolver(library);

    const auto resolved = catalogResolver.resolve(unnumbered({.title = QStringLiteral("Show"),
                                                              .specialLabel = QStringLiteral("13.5"),
                                                              .specificTitles = {QStringLiteral("SHOW")}}));

    QVERIFY(!resolved.episode().has_value());
}

void EpisodeRecognitionServiceTests::failedLibraryReadIsLogged() {
    library.fail = true;
    QStringList warnings;
    CatalogEpisodeCandidateResolver catalogResolver(library, {}, [&warnings](const QString &line) { warnings.append(line); });

    (void)catalogResolver.resolve(onePiece(6));
    QCOMPARE(warnings, QStringList{QStringLiteral("The library could not be read: database is locked")});
}

void EpisodeRecognitionServiceTests::failedLibraryReadKeepsAFirstEpisodeUnderTheMovieRule() {
    // The type of a known media is unknown here, and a movie must not complete after the minimum time.
    library.fail = true;
    CatalogEpisodeCandidateResolver catalogResolver(library);

    QVERIFY(catalogResolver.resolve(EpisodeCandidate::create(QStringLiteral("Film"), 40, std::nullopt, 1, 1.0).value())
                .isSingleEpisode());
    QVERIFY(!catalogResolver.resolve(EpisodeCandidate::create(QStringLiteral("Show"), 21, 1, 2, 1.0).value())
                 .isSingleEpisode());
}

void EpisodeRecognitionServiceTests::catalogResolverLogsTheChosenMedia() {
    QStringList log;
    CatalogEpisodeCandidateResolver catalogResolver(library, [&log](const QString &line) { log.append(line); });

    const auto resolved = catalogResolver.resolve(
        EpisodeCandidate::create(QStringLiteral("One Piece"), std::nullopt, 1, 6, 0.9).value());

    QVERIFY(resolved.mediaId().has_value());
    QCOMPARE(log, QStringList{QStringLiteral("'One Piece' was associated with media %1: %2")
                                  .arg(*resolved.mediaId()).arg(resolved.episodeKey())});
}

QTEST_MAIN(EpisodeRecognitionServiceTests)
#include "EpisodeRecognitionServiceTests.moc"
