#include <QSignalSpy>
#include <QtTest>

#include "../../src/presentation/recognition/NowWatchingController.h"

namespace {
const QDateTime Start(QDate(2026, 10, 17), QTime(20, 0), QTimeZone::UTC);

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
    bool fail = false;
    int reads = 0;
};

Media onePiece() {
    Media media;
    media.Id = 21;
    media.Name = QStringLiteral("One Piece");
    media.ConsumedChapters = 5;
    media.TotalChapters = 12;
    media.CoverLargeUrl = QStringLiteral("https://img/one-piece-large.jpg");
    media.ListStatus = UserListStatus::Current;
    media.Synopsis = QStringLiteral("Pirates and a straw hat.");
    return media;
}

PlaybackSession session(const QString &key, const QDateTime &startedAt, const QString &plugin = QStringLiteral("plex")) {
    return {.id = PlaybackSessionId::create(plugin, key).value(), .userId = QStringLiteral("1"),
            .deviceId = QStringLiteral("o9w0fn8zxpq1"), .userName = QStringLiteral("owner"),
            .deviceName = QStringLiteral("Living Room TV"), .startedAt = startedAt,
            .details = {.sourceTitle = QStringLiteral("One Piece"), .title = QStringLiteral("Romance Dawn"),
                        .summary = QStringLiteral("Luffy sets sail."), .durationSeconds = 1440,
                        .airDate = QDate(1999, 10, 20)}};
}

EpisodeCandidate candidate(const std::optional<int> mediaId, const int episode = 6) {
    return EpisodeCandidate::create(QStringLiteral("One Piece"), mediaId, 1, episode, 0.9).value();
}
}

class NowWatchingControllerTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void inactiveWithoutSessions();
    void associatedSessionShowsAnimeFromDatabase();
    void unassociatedSessionShowsEpisodeOnly();
    void omitsMissingEpisodeFields();
    void defaultsToMostRecentSession();
    void selectSessionSwitchesCurrent();
    void selectionMovesWhenSelectedSessionEnds();
    void mediaReadFailureFallsBackToUnassociatedAndWarns();
    void emitsChangedWhenRegistryChanges();
    void destroyedControllerStopsListeningToRegistry();
    void neverExposesRemoteCoverUrls();
    void requestsCoverOnceWhenItsSourceHasNotBeenResolved();
    void placeholderFallbackWarnsOnceWhenMediaHasNoCoverMetadata();
    void qmlCoverLoadFailureWarnsAndIsForwardedOnce();
    void sessionsCarryCardData();
    void fallsBackToIdsWithoutDisplayNames();
    void showsTheNameOfThePlugin();
    void unknownPluginAppearsAsRecorded();
    void exposesPausedStateFromThePlayer();
    void stateAndDetailChangesDoNotRereadTheLibrary();
    void unknownMediaIsNotRereadOnEveryRefresh();
    void invalidatingTheLibraryRereadsOnce();
    void burstOfRegistryChangesRefreshesOnce();
    void persistentReadFailureWarnsOnce();
    void currentCarriesMediaIdAndAnimeSynopsisOnlyWhenAssociated();
    void currentCarriesAnimeDetailsForTheDetailsPanel();
    void cardsTellMoviesSpecialsAndSingleEpisodesApart();

private:
    ActiveSessionRegistry registry;
    FakeLibrary library;
};

void NowWatchingControllerTests::init() {
    registry = ActiveSessionRegistry();
    library = FakeLibrary();
    library.items = {onePiece()};
}

void NowWatchingControllerTests::inactiveWithoutSessions() {
    NowWatchingController controller(registry, library);

    controller.Refresh();

    QVERIFY(!controller.active());
    QVERIFY(controller.sessions().isEmpty());
    QVERIFY(controller.current().isEmpty());
}

void NowWatchingControllerTests::associatedSessionShowsAnimeFromDatabase() {
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    NowWatchingController controller(registry, library);
    controller.SetCoverSource([](const int mediaId) {
        return mediaId == 21 ? QStringLiteral("file:///cache/21.jpg") : QString();
    });
    controller.SetPluginNames([](const QString &) { return QStringLiteral("Plex"); });

    controller.Refresh();

    const auto current = controller.current();
    QVERIFY(controller.active());
    QVERIFY(current.value(QStringLiteral("associated")).toBool());
    QCOMPARE(current.value(QStringLiteral("animeTitle")).toString(), QStringLiteral("One Piece"));
    QCOMPARE(current.value(QStringLiteral("progress")).toString(), QStringLiteral("5/12"));
    QCOMPARE(current.value(QStringLiteral("coverUrl")).toString(), QStringLiteral("file:///cache/21.jpg"));
    QCOMPARE(current.value(QStringLiteral("listStatus")).toString(), QStringLiteral("current"));
    QCOMPARE(current.value(QStringLiteral("season")).toInt(), 1);
    QCOMPARE(current.value(QStringLiteral("episode")).toInt(), 6);
    QCOMPARE(current.value(QStringLiteral("episodeTitle")).toString(), QStringLiteral("Romance Dawn"));
    QCOMPARE(current.value(QStringLiteral("summary")).toString(), QStringLiteral("Luffy sets sail."));
    QCOMPARE(current.value(QStringLiteral("duration")).toString(), QStringLiteral("24 min"));
    QCOMPARE(current.value(QStringLiteral("airDate")).toString(), QStringLiteral("20/10/1999"));
    QCOMPARE(current.value(QStringLiteral("source")).toString(), QStringLiteral("Plex"));
    QCOMPARE(current.value(QStringLiteral("user")).toString(), QStringLiteral("owner"));
    QCOMPARE(current.value(QStringLiteral("device")).toString(), QStringLiteral("Living Room TV"));
}

void NowWatchingControllerTests::unassociatedSessionShowsEpisodeOnly() {
    registry.start(session(QStringLiteral("a"), Start), candidate(std::nullopt));
    NowWatchingController controller(registry, library);

    controller.Refresh();

    const auto current = controller.current();
    QVERIFY(!current.value(QStringLiteral("associated")).toBool());
    QVERIFY(!current.contains(QStringLiteral("animeTitle")));
    QVERIFY(!current.contains(QStringLiteral("progress")));
    QCOMPARE(current.value(QStringLiteral("sourceTitle")).toString(), QStringLiteral("One Piece"));
    QCOMPARE(current.value(QStringLiteral("episodeTitle")).toString(), QStringLiteral("Romance Dawn"));
}

void NowWatchingControllerTests::omitsMissingEpisodeFields() {
    auto bare = session(QStringLiteral("a"), Start, QStringLiteral("mpv"));
    bare.details = {.sourceTitle = QStringLiteral("ep06.mkv")};
    registry.start(bare, candidate(21));
    NowWatchingController controller(registry, library);

    controller.Refresh();

    const auto current = controller.current();
    for (const auto *key : {"episodeTitle", "summary", "duration", "airDate"}) {
        QVERIFY2(!current.contains(QString::fromLatin1(key)), key);
    }
    QCOMPARE(current.value(QStringLiteral("source")).toString(), QStringLiteral("mpv"));
}

void NowWatchingControllerTests::defaultsToMostRecentSession() {
    registry.start(session(QStringLiteral("old"), Start), candidate(21, 1));
    registry.start(session(QStringLiteral("new"), Start.addSecs(60)), candidate(21, 2));
    NowWatchingController controller(registry, library);

    controller.Refresh();

    QCOMPARE(controller.sessions().size(), 2);
    QCOMPARE(controller.selectedSessionKey(), QStringLiteral("plex:new"));
    QCOMPARE(controller.current().value(QStringLiteral("episode")).toInt(), 2);
    QVERIFY(controller.sessions().first().toMap().value(QStringLiteral("label")).toString().contains(QStringLiteral("owner")));
}

void NowWatchingControllerTests::selectSessionSwitchesCurrent() {
    registry.start(session(QStringLiteral("old"), Start), candidate(21, 1));
    registry.start(session(QStringLiteral("new"), Start.addSecs(60)), candidate(21, 2));
    NowWatchingController controller(registry, library);
    controller.Refresh();

    controller.SelectSession(QStringLiteral("plex:old"));

    QCOMPARE(controller.selectedSessionKey(), QStringLiteral("plex:old"));
    QCOMPARE(controller.current().value(QStringLiteral("episode")).toInt(), 1);
    controller.SelectSession(QStringLiteral("plex:missing"));
    QCOMPARE(controller.selectedSessionKey(), QStringLiteral("plex:old"));
}

void NowWatchingControllerTests::selectionMovesWhenSelectedSessionEnds() {
    registry.start(session(QStringLiteral("old"), Start), candidate(21, 1));
    registry.start(session(QStringLiteral("new"), Start.addSecs(60)), candidate(21, 2));
    NowWatchingController controller(registry, library);
    controller.Refresh();

    registry.stop(session(QStringLiteral("new"), Start).id);
    controller.Refresh();
    QCOMPARE(controller.selectedSessionKey(), QStringLiteral("plex:old"));

    registry.stop(session(QStringLiteral("old"), Start).id);
    controller.Refresh();
    QVERIFY(!controller.active());
    QVERIFY(controller.selectedSessionKey().isEmpty());
    QVERIFY(controller.current().isEmpty());
}

void NowWatchingControllerTests::mediaReadFailureFallsBackToUnassociatedAndWarns() {
    library.fail = true;
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    QStringList warnings;
    NowWatchingController controller(registry, library, [&warnings](const QString &message) { warnings.append(message); });

    controller.Refresh();

    QVERIFY(!controller.current().value(QStringLiteral("associated")).toBool());
    QCOMPARE(controller.current().value(QStringLiteral("episodeTitle")).toString(), QStringLiteral("Romance Dawn"));
    QCOMPARE(warnings.size(), 1);
}

void NowWatchingControllerTests::emitsChangedWhenRegistryChanges() {
    NowWatchingController controller(registry, library);
    QSignalSpy changed(&controller, &NowWatchingController::changed);

    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    QTRY_VERIFY(changed.count() >= 1);

    QVERIFY(controller.active());
}

void NowWatchingControllerTests::destroyedControllerStopsListeningToRegistry() {
    auto controller = std::make_unique<NowWatchingController>(registry, library);
    controller.reset();
    int replacement = 0;

    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    QCoreApplication::processEvents();
    registry.setChangedCallback([&replacement] { ++replacement; });
    registry.stop(session(QStringLiteral("a"), Start).id);

    QCOMPARE(replacement, 1);
}

void NowWatchingControllerTests::neverExposesRemoteCoverUrls() {
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    NowWatchingController controller(registry, library);

    controller.Refresh();

    QVERIFY(!controller.current().contains(QStringLiteral("coverUrl")));
}

void NowWatchingControllerTests::requestsCoverOnceWhenItsSourceHasNotBeenResolved() {
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    QStringList warnings;
    NowWatchingController controller(registry, library,
                                     [&warnings](const QString &message) { warnings.append(message); });
    QSignalSpy coverRequested(&controller, SIGNAL(coverRequested(int)));
    QVERIFY(coverRequested.isValid());
    controller.SetCoverSource([](int) { return QString(); });

    controller.Refresh();
    controller.Refresh();

    QCOMPARE(coverRequested.count(), 1);
    QCOMPARE(coverRequested.first().first().toInt(), 21);
    QVERIFY(warnings.isEmpty());
}

void NowWatchingControllerTests::placeholderFallbackWarnsOnceWhenMediaHasNoCoverMetadata() {
    library.items.first().CoverLargeUrl.clear();
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    QStringList warnings;
    NowWatchingController controller(registry, library,
                                     [&warnings](const QString &message) { warnings.append(message); });
    controller.SetCoverSource([](int) { return QString(); });

    controller.Refresh();
    controller.Refresh();

    QCOMPARE(warnings.size(), 1);
    QVERIFY(warnings.first().contains(QStringLiteral("21")));
    QVERIFY(warnings.first().contains(QStringLiteral("cover metadata"), Qt::CaseInsensitive));
    QVERIFY(warnings.first().contains(QStringLiteral("placeholder"), Qt::CaseInsensitive));
}

void NowWatchingControllerTests::qmlCoverLoadFailureWarnsAndIsForwardedOnce() {
    QStringList warnings;
    NowWatchingController controller(registry, library,
                                     [&warnings](const QString &message) { warnings.append(message); });
    QSignalSpy coverLoadFailed(&controller, SIGNAL(coverLoadFailed(int)));
    QVERIFY(coverLoadFailed.isValid());

    QVERIFY(QMetaObject::invokeMethod(&controller, "ReportCoverLoadFailure", Q_ARG(int, 21)));
    QVERIFY(QMetaObject::invokeMethod(&controller, "ReportCoverLoadFailure", Q_ARG(int, 21)));

    QCOMPARE(coverLoadFailed.count(), 1);
    QCOMPARE(coverLoadFailed.first().first().toInt(), 21);
    QCOMPARE(warnings.size(), 1);
    QVERIFY(warnings.first().contains(QStringLiteral("21")));
    QVERIFY(warnings.first().contains(QStringLiteral("could not load"), Qt::CaseInsensitive));
    QVERIFY(warnings.first().contains(QStringLiteral("placeholder"), Qt::CaseInsensitive));
}

void NowWatchingControllerTests::sessionsCarryCardData() {
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    NowWatchingController controller(registry, library);
    controller.SetCoverSource([](int) { return QStringLiteral("file:///cache/21.jpg"); });
    controller.SetPluginNames([](const QString &) { return QStringLiteral("Plex"); });

    controller.Refresh();

    const auto card = controller.sessions().first().toMap();
    QCOMPARE(card.value(QStringLiteral("key")).toString(), QStringLiteral("plex:a"));
    QCOMPARE(card.value(QStringLiteral("animeTitle")).toString(), QStringLiteral("One Piece"));
    QCOMPARE(card.value(QStringLiteral("coverUrl")).toString(), QStringLiteral("file:///cache/21.jpg"));
    QCOMPARE(card.value(QStringLiteral("source")).toString(), QStringLiteral("Plex"));
    QCOMPARE(card.value(QStringLiteral("user")).toString(), QStringLiteral("owner"));
    QCOMPARE(card.value(QStringLiteral("episode")).toInt(), 6);
    QCOMPARE(card.value(QStringLiteral("episodeTitle")).toString(), QStringLiteral("Romance Dawn"));
    QVERIFY(card.value(QStringLiteral("selected")).toBool());
}

void NowWatchingControllerTests::currentCarriesMediaIdAndAnimeSynopsisOnlyWhenAssociated() {
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    registry.start(session(QStringLiteral("b"), Start.addSecs(60)), candidate(std::nullopt));
    NowWatchingController controller(registry, library);
    controller.Refresh();

    QVERIFY(!controller.current().contains(QStringLiteral("mediaId")));
    QVERIFY(!controller.current().contains(QStringLiteral("animeSynopsis")));
    controller.SelectSession(QStringLiteral("plex:a"));

    QCOMPARE(controller.current().value(QStringLiteral("mediaId")).toInt(), 21);
    QCOMPARE(controller.current().value(QStringLiteral("animeSynopsis")).toString(), QStringLiteral("Pirates and a straw hat."));
    QVERIFY(!controller.sessions().at(1).toMap().value(QStringLiteral("selected")).toBool());
}

void NowWatchingControllerTests::fallsBackToIdsWithoutDisplayNames() {
    auto bare = session(QStringLiteral("a"), Start);
    bare.userName.clear();
    bare.deviceName.clear();
    registry.start(bare, candidate(21));
    NowWatchingController controller(registry, library);

    controller.Refresh();

    QCOMPARE(controller.current().value(QStringLiteral("user")).toString(), QStringLiteral("1"));
    QCOMPARE(controller.current().value(QStringLiteral("device")).toString(), QStringLiteral("o9w0fn8zxpq1"));
}

void NowWatchingControllerTests::exposesPausedStateFromThePlayer() {
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    NowWatchingController controller(registry, library);
    controller.Refresh();
    QVERIFY(!controller.current().value(QStringLiteral("paused")).toBool());

    registry.updateState(session(QStringLiteral("a"), Start).id, PlaybackState::Paused);
    controller.Refresh();

    QVERIFY(controller.current().value(QStringLiteral("paused")).toBool());
    QVERIFY(controller.sessions().first().toMap().value(QStringLiteral("paused")).toBool());
}

void NowWatchingControllerTests::stateAndDetailChangesDoNotRereadTheLibrary() {
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    NowWatchingController controller(registry, library);
    controller.Refresh();
    const auto readsAfterStart = library.reads;

    registry.updateState(session(QStringLiteral("a"), Start).id, PlaybackState::Paused);
    registry.updateDetails(session(QStringLiteral("a"), Start).id, {.title = QStringLiteral("Other")});
    QCoreApplication::processEvents();
    controller.Refresh();

    QCOMPARE(readsAfterStart, 1);
    QCOMPARE(library.reads, 1);
    QCOMPARE(controller.current().value(QStringLiteral("episodeTitle")).toString(), QStringLiteral("Other"));
}

void NowWatchingControllerTests::unknownMediaIsNotRereadOnEveryRefresh() {
    registry.start(session(QStringLiteral("a"), Start), candidate(99));
    NowWatchingController controller(registry, library);

    controller.Refresh();
    controller.Refresh();
    controller.Refresh();

    QCOMPARE(library.reads, 1);
    QVERIFY(!controller.current().value(QStringLiteral("associated")).toBool());
}

void NowWatchingControllerTests::invalidatingTheLibraryRereadsOnce() {
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    NowWatchingController controller(registry, library);
    controller.Refresh();
    library.items.first().ConsumedChapters = 6;

    controller.InvalidateLibrary();
    QCoreApplication::processEvents();
    controller.Refresh();

    QCOMPARE(library.reads, 2);
    QCOMPARE(controller.current().value(QStringLiteral("progress")).toString(), QStringLiteral("6/12"));
}

void NowWatchingControllerTests::burstOfRegistryChangesRefreshesOnce() {
    NowWatchingController controller(registry, library);
    QSignalSpy changed(&controller, &NowWatchingController::changed);

    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    registry.updateState(session(QStringLiteral("a"), Start).id, PlaybackState::Paused);
    registry.updateDetails(session(QStringLiteral("a"), Start).id, {.title = QStringLiteral("x")});
    QCoreApplication::processEvents();

    QCOMPARE(changed.count(), 1);
}

void NowWatchingControllerTests::persistentReadFailureWarnsOnce() {
    library.fail = true;
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    QStringList warnings;
    NowWatchingController controller(registry, library, [&warnings](const QString &message) { warnings.append(message); });

    controller.Refresh();
    controller.Refresh();
    controller.Refresh();

    QCOMPARE(warnings.size(), 1);
}

void NowWatchingControllerTests::currentCarriesAnimeDetailsForTheDetailsPanel() {
    registry.start(session(QStringLiteral("a"), Start), candidate(21));
    NowWatchingController controller(registry, library);
    controller.SetCoverSource([](const int) { return QStringLiteral("file:///covers/21.jpg"); });
    controller.Refresh();

    const auto details = controller.current().value(QStringLiteral("details")).toMap();

    QCOMPARE(details.value(QStringLiteral("selectedTitle")).toString(), QStringLiteral("One Piece"));
    QCOMPARE(details.value(QStringLiteral("selectedSynopsis")).toString(), QStringLiteral("Pirates and a straw hat."));
    QCOMPARE(details.value(QStringLiteral("selectedProgress")).toString(), QStringLiteral("5/12"));
    QCOMPARE(details.value(QStringLiteral("selectedCoverSource")).toString(), QStringLiteral("file:///covers/21.jpg"));
    for (const auto &key : {"selectedAlternativeNames", "selectedAverageScore", "selectedMediaInPersonalList",
                            "selectedMediaLinks", "selectedNextAiringLabel", "selectedScore", "selectedSeasonLabel",
                            "selectedStatusLabel", "selectedTypeLabel"}) {
        QVERIFY2(details.contains(QString::fromLatin1(key)), key);
    }
}

void NowWatchingControllerTests::cardsTellMoviesSpecialsAndSingleEpisodesApart() {
    registry.start(session(QStringLiteral("a"), Start),
                   EpisodeCandidate::create({.title = QStringLiteral("Film"), .mediaId = 21, .episode = 1, .isMovie = true,
                                             .isSingleEpisode = true, .confidence = 0.9}).value());
    registry.start(session(QStringLiteral("b"), Start),
                   EpisodeCandidate::create({.title = QStringLiteral("One Piece"), .mediaId = 21,
                                             .specialLabel = QStringLiteral("13.5"), .confidence = 0.9}).value());
    registry.start(session(QStringLiteral("c"), Start),
                   EpisodeCandidate::create({.title = QStringLiteral("Film"), .isMovie = true, .confidence = 0.9}).value());
    registry.start(session(QStringLiteral("d"), Start), candidate(21));
    NowWatchingController controller(registry, library);

    controller.Refresh();

    const auto card = [&controller](const QString &key) {
        for (const auto &value : controller.sessions()) {
            if (value.toMap().value(QStringLiteral("key")) == QStringLiteral("plex:") + key) return value.toMap();
        }
        return QVariantMap();
    };
    QVERIFY(card(QStringLiteral("a")).value(QStringLiteral("singleEpisode")).toBool());
    QVERIFY(!card(QStringLiteral("b")).contains(QStringLiteral("episode")));
    QCOMPARE(card(QStringLiteral("b")).value(QStringLiteral("specialLabel")).toString(), QStringLiteral("13.5"));
    QVERIFY(!card(QStringLiteral("b")).value(QStringLiteral("singleEpisode")).toBool());
    QVERIFY(card(QStringLiteral("c")).value(QStringLiteral("movie")).toBool());
    QVERIFY(!card(QStringLiteral("d")).value(QStringLiteral("singleEpisode")).toBool());
    QVERIFY(!card(QStringLiteral("d")).value(QStringLiteral("movie")).toBool());
}

void NowWatchingControllerTests::showsTheNameOfThePlugin() {
    registry.start(session(QStringLiteral("a"), Start, QStringLiteral("crunchyroll")), candidate(21));
    NowWatchingController controller(registry, library);
    controller.SetPluginNames([](const QString &id) {
        return id == QStringLiteral("crunchyroll") ? QStringLiteral("Crunchyroll") : id;
    });

    controller.Refresh();

    QCOMPARE(controller.current().value(QStringLiteral("source")).toString(), QStringLiteral("Crunchyroll"));
    const auto label = controller.sessions().first().toMap().value(QStringLiteral("label")).toString();
    QVERIFY2(label.endsWith(QStringLiteral("Crunchyroll")), qPrintable(label));
}

void NowWatchingControllerTests::unknownPluginAppearsAsRecorded() {
    registry.start(session(QStringLiteral("a"), Start, QStringLiteral("retired")), candidate(21));
    NowWatchingController controller(registry, library);

    controller.Refresh();

    QCOMPARE(controller.current().value(QStringLiteral("source")).toString(), QStringLiteral("retired"));
}

QTEST_MAIN(NowWatchingControllerTests)
#include "NowWatchingControllerTests.moc"
