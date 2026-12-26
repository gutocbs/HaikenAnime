#include <QtTest>

#include "../../src/application/recognition/PlaybackObservationService.h"
#include "../../src/infrastructure/recognition/crunchyroll/CrunchyrollPlaybackTracker.h"

namespace {
const QDateTime Start(QDate(2026, 12, 25), QTime(20, 0), QTimeZone::UTC);

QDateTime At(const int seconds) {
    return Start.addSecs(seconds);
}

/// Played long before Start unless told otherwise, so the first history is only a reference.
CrunchyrollHistoryItem Item(const int playhead, const QString &contentId = QStringLiteral("A"),
                            const int playedAt = -3600) {
    return {.contentId = contentId,
            .kind = CrunchyrollKind::Episode,
            .seriesTitle = QStringLiteral("Frieren"),
            .title = QStringLiteral("Episode ") + contentId,
            .displayNumber = QStringLiteral("3"),
            .seasonNumber = 1,
            .episodeNumber = 3,
            .durationSeconds = 1440,
            .sequenceNumber = 3.0,
            .playheadSeconds = playhead,
            .datePlayed = At(playedAt)};
}

/// Writes each event as short text, with instants in seconds after Start.
class Recorder final : public IPlaybackObserver {
public:
    void onSessionStarted(const PlaybackSession &session, const EpisodeCandidate &candidate) override {
        sessions.append(session);
        candidates.append(candidate);
        events.append(QStringLiteral("started %1").arg(session.details.title.last(1)));
        if (next) next->start(session, candidate);
    }
    void onSessionUpdated(const PlaybackSessionId &id, const PlaybackSnapshot &snapshot) override {
        events.append(QStringLiteral("%1 %2").arg(snapshot.state == PlaybackState::Playing ? QStringLiteral("playing")
                                                                                          : QStringLiteral("paused"))
                          .arg(Start.secsTo(snapshot.observedAt)));
        if (next) next->update(id, snapshot);
    }
    void onSessionStopped(const PlaybackSessionId &id, const StopReason reason) override {
        events.append(reason == StopReason::Replaced ? QStringLiteral("replaced")
                      : reason == StopReason::Closed ? QStringLiteral("closed")
                                                     : QStringLiteral("unavailable"));
        if (next) next->stop(id, reason);
    }

    QStringList events;
    QList<PlaybackSession> sessions;
    QList<EpisodeCandidate> candidates;
    PlaybackObservationService *next = nullptr;
};

struct Fixture {
    Recorder recorder;
    QStringList log;
    CrunchyrollPlaybackTracker tracker{[this](const QString &line) { log.append(line); }};

    void Poll(const int seconds, const QList<CrunchyrollHistoryItem> &items) {
        tracker.Apply(items, At(seconds), recorder);
    }
    void Poll(const int seconds, const int playhead) { Poll(seconds, QList{Item(playhead)}); }
};
}

class CrunchyrollPlaybackTrackerTests final : public QObject {
    Q_OBJECT

private slots:
    void firstHistoryIsOnlyAReference();
    void firstHistoryReportsWhatIsPlayingNow();
    void firstHistoryChecksThePlayedTime_data();
    void firstHistoryChecksThePlayedTime();
    void stoppedBeforeTheFirstHistoryCountsNothing();
    void playheadChangeStartsASession();
    void newItemAfterTheReferenceStartsASession();
    void olderItemEnteringTheHistoryIsNotEvidence();
    void datePlayedAloneIsNotEvidence();
    void steadyPlaybackReportsPlaying();
    void slowPollingStillCountsAsPlayback();
    void missedStepIsNotAPause();
    void pauseUsesTheLastEvidenceTime();
    void resumeAfterPauseContinuesTheSession();
    void seekIsNotCounted_data();
    void seekIsNotCounted();
    void anotherEpisodeReplacesTheSession();
    void mostRecentItemWins();
    void silenceClosesTheSession();
    void returningSoonReusesTheSessionKey();
    void suspendedComputerDoesNotCount();
    void duplicatedItemUsesTheMostRecent();
    void specialAndMovieAreTrackedButNotReported();
    void stopKeepsTheReferenceAndResetForgetsIt();
    void candidateUsesTheOriginalNumbers();
    void pausesAndSeeksAddNoTime();
    void episodeCompletesAfterThreeMinutes();
};

void CrunchyrollPlaybackTrackerTests::firstHistoryIsOnlyAReference() {
    Fixture fixture;
    fixture.Poll(0, 700);
    fixture.Poll(30, 700);

    QVERIFY(fixture.recorder.events.isEmpty());
}

void CrunchyrollPlaybackTrackerTests::firstHistoryReportsWhatIsPlayingNow() {
    Fixture fixture;
    fixture.Poll(0, {Item(700, "A", -20), Item(100, "B", -4000)});
    fixture.Poll(30, {Item(730, "A", 10), Item(100, "B", -4000)});

    QCOMPARE(fixture.recorder.events, QStringList({"started A", "playing 0", "playing 30"}));
}

void CrunchyrollPlaybackTrackerTests::firstHistoryChecksThePlayedTime_data() {
    QTest::addColumn<int>("playedAt");
    QTest::addColumn<bool>("playing");
    QTest::newRow("one update ago") << -30 << true;
    QTest::newRow("last accepted second") << -75 << true;
    QTest::newRow("too old") << -76 << false;
    QTest::newRow("computer clock slightly late") << 75 << true;
    QTest::newRow("computer clock wrong") << 76 << false;
}

void CrunchyrollPlaybackTrackerTests::firstHistoryChecksThePlayedTime() {
    QFETCH(int, playedAt);
    QFETCH(bool, playing);
    Fixture fixture;
    fixture.Poll(0, {Item(700, "A", playedAt)});

    QCOMPARE(!fixture.recorder.events.isEmpty(), playing);
}

void CrunchyrollPlaybackTrackerTests::stoppedBeforeTheFirstHistoryCountsNothing() {
    Fixture fixture;
    for (const int seconds : {0, 30, 60, 90}) fixture.Poll(seconds, {Item(700, "A", -20)});

    // Paused with the time of the start: no playback was proved after it.
    QCOMPARE(fixture.recorder.events, QStringList({"started A", "playing 0", "paused 0"}));
    QVERIFY(fixture.log.last().startsWith("Crunchyroll session paused: "));
    fixture.Poll(120, {Item(730, "A", 110)});
    QVERIFY(fixture.log.last().startsWith("Crunchyroll session resumed: "));
}

void CrunchyrollPlaybackTrackerTests::playheadChangeStartsASession() {
    Fixture fixture;
    fixture.Poll(0, 700);
    fixture.Poll(30, 730);

    QCOMPARE(fixture.recorder.events, QStringList({"started A", "playing 30"}));
    const auto &session = fixture.recorder.sessions.first();
    QCOMPARE(session.id.pluginId(), QStringLiteral("crunchyroll"));
    QCOMPARE(session.id.sessionKey(), QStringLiteral("A:%1").arg(At(30).toSecsSinceEpoch()));
    QCOMPARE(session.startedAt, At(30));
    QCOMPARE(session.details.sourceTitle, QStringLiteral("Frieren"));
    QCOMPARE(session.details.durationSeconds, 1440);
}

void CrunchyrollPlaybackTrackerTests::newItemAfterTheReferenceStartsASession() {
    Fixture fixture;
    fixture.Poll(0, QList<CrunchyrollHistoryItem>());
    fixture.Poll(30, {Item(10, "B", 20)});

    QCOMPARE(fixture.recorder.events, QStringList({"started B", "playing 30"}));
}

void CrunchyrollPlaybackTrackerTests::olderItemEnteringTheHistoryIsNotEvidence() {
    Fixture fixture;
    fixture.Poll(0, {Item(700)});
    fixture.Poll(30, {Item(700), Item(100, "B", -7200)});

    QVERIFY(fixture.recorder.events.isEmpty());
}

void CrunchyrollPlaybackTrackerTests::datePlayedAloneIsNotEvidence() {
    Fixture fixture;
    fixture.Poll(0, {Item(700)});
    fixture.Poll(30, {Item(700, "A", 30)});

    QVERIFY(fixture.recorder.events.isEmpty());
}

void CrunchyrollPlaybackTrackerTests::steadyPlaybackReportsPlaying() {
    Fixture fixture;
    for (int second = 0; second <= 120; second += 30) fixture.Poll(second, 700 + second);

    QCOMPARE(fixture.recorder.events,
             QStringList({"started A", "playing 30", "playing 60", "playing 90", "playing 120"}));
}

void CrunchyrollPlaybackTrackerTests::slowPollingStillCountsAsPlayback() {
    Fixture fixture;
    for (int second = 0; second <= 180; second += 60) fixture.Poll(second, 700 + second);

    QCOMPARE(fixture.recorder.events, QStringList({"started A", "playing 60", "playing 120", "playing 180"}));
}

void CrunchyrollPlaybackTrackerTests::missedStepIsNotAPause() {
    Fixture fixture;
    fixture.Poll(0, 700);
    fixture.Poll(30, 730);
    fixture.Poll(45, 730);
    fixture.Poll(60, 760);

    QCOMPARE(fixture.recorder.events, QStringList({"started A", "playing 30", "playing 60"}));
}

void CrunchyrollPlaybackTrackerTests::pauseUsesTheLastEvidenceTime() {
    Fixture fixture;
    fixture.Poll(0, 700);
    fixture.Poll(30, 730);
    fixture.Poll(60, 760);
    fixture.Poll(134, 760);
    QCOMPARE(fixture.recorder.events.last(), QStringLiteral("playing 60"));
    fixture.Poll(135, 760);
    fixture.Poll(165, 760);

    QCOMPARE(fixture.recorder.events, QStringList({"started A", "playing 30", "playing 60", "paused 60"}));
}

void CrunchyrollPlaybackTrackerTests::resumeAfterPauseContinuesTheSession() {
    Fixture fixture;
    fixture.Poll(0, 700);
    fixture.Poll(30, 730);
    fixture.Poll(120, 730);
    fixture.Poll(200, 760);

    QCOMPARE(fixture.recorder.events, QStringList({"started A", "playing 30", "paused 30", "playing 200"}));
}

void CrunchyrollPlaybackTrackerTests::seekIsNotCounted_data() {
    QTest::addColumn<int>("playhead");
    QTest::addColumn<bool>("counted");
    QTest::newRow("forward") << 1300 << false;
    QTest::newRow("backward") << 100 << false;
    QTest::newRow("just within double speed") << 820 << true;
    QTest::newRow("just beyond double speed") << 821 << false;
}

void CrunchyrollPlaybackTrackerTests::seekIsNotCounted() {
    QFETCH(int, playhead);
    QFETCH(bool, counted);
    Fixture fixture;
    fixture.Poll(0, 700);
    fixture.Poll(30, 730);
    fixture.Poll(60, playhead);

    auto expected = QStringList({"started A", "playing 30", "paused 30", "playing 60"});
    if (counted) expected.removeAt(2);
    QCOMPARE(fixture.recorder.events, expected);
}

void CrunchyrollPlaybackTrackerTests::anotherEpisodeReplacesTheSession() {
    Fixture fixture;
    fixture.Poll(0, {Item(700), Item(10, "B", -7200)});
    fixture.Poll(30, {Item(730, "A", 30), Item(10, "B", -7200)});
    fixture.Poll(60, {Item(40, "B", 60), Item(730, "A", 30)});

    QCOMPARE(fixture.recorder.events,
             QStringList({"started A", "playing 30", "replaced", "started B", "playing 60"}));
}

void CrunchyrollPlaybackTrackerTests::mostRecentItemWins() {
    Fixture fixture;
    fixture.Poll(0, {Item(700), Item(10, "B")});
    fixture.Poll(30, {Item(730, "A", 20), Item(40, "B", 30)});
    fixture.Poll(60, {Item(730, "A", 20), Item(70, "B", 60)});

    QCOMPARE(fixture.recorder.events, QStringList({"started B", "playing 30", "playing 60"}));
}

void CrunchyrollPlaybackTrackerTests::silenceClosesTheSession() {
    Fixture fixture;
    fixture.Poll(0, 700);
    for (int second = 30; second < 330; second += 30) fixture.Poll(second, 730);
    QCOMPARE(fixture.recorder.events, QStringList({"started A", "playing 30", "paused 30"}));
    fixture.Poll(330, 730);
    fixture.Poll(360, 730);

    QCOMPARE(fixture.recorder.events, QStringList({"started A", "playing 30", "paused 30", "closed"}));
}

void CrunchyrollPlaybackTrackerTests::returningSoonReusesTheSessionKey() {
    constexpr int hour = 3600;
    Fixture fixture;
    fixture.Poll(0, 700);
    fixture.Poll(30, 730);
    fixture.Poll(400, 730);
    fixture.Poll(hour, 760);
    fixture.Poll(hour + 400, 760);
    fixture.Poll(8 * hour, 790);

    const auto &sessions = fixture.recorder.sessions;
    QCOMPARE(sessions.size(), 3);
    QCOMPARE(sessions.at(1).id, sessions.at(0).id);
    QCOMPARE(sessions.at(1).startedAt, At(hour));
    QVERIFY(sessions.at(2).id != sessions.at(0).id);
}

void CrunchyrollPlaybackTrackerTests::suspendedComputerDoesNotCount() {
    Fixture fixture;
    fixture.Poll(0, 700);
    fixture.Poll(30, 730);
    fixture.Poll(7230, 760);

    QCOMPARE(fixture.recorder.events,
             QStringList({"started A", "playing 30", "closed", "started A", "playing 7230"}));
}

void CrunchyrollPlaybackTrackerTests::duplicatedItemUsesTheMostRecent() {
    Fixture fixture;
    fixture.Poll(0, {Item(700), Item(100, "A", -7200)});
    fixture.Poll(30, {Item(100, "A", -7200), Item(730, "A", 30)});
    fixture.Poll(60, {Item(760, "A", 60), Item(100, "A", -7200)});

    QCOMPARE(fixture.recorder.events, QStringList({"started A", "playing 30", "playing 60"}));
}

void CrunchyrollPlaybackTrackerTests::specialAndMovieAreTrackedButNotReported() {
    Fixture fixture;
    const auto unnumbered = [](const int second, const QString &id, const CrunchyrollKind kind) {
        auto item = Item(second, id, second);
        item.kind = kind;
        item.episodeNumber.reset();
        return item;
    };
    fixture.Poll(0, {Item(700)});
    for (int second = 30; second <= 90; second += 30) {
        fixture.Poll(second, {unnumbered(second, "S", CrunchyrollKind::Episode)});
    }
    for (int second = 120; second <= 180; second += 30) {
        fixture.Poll(second, {unnumbered(second, "M", CrunchyrollKind::Movie)});
    }

    QVERIFY(fixture.recorder.events.isEmpty());
    QCOMPARE(fixture.log.size(), 2);

    // The special still replaces an episode that was being watched.
    fixture.Poll(210, {Item(10, "B", 210)});
    fixture.Poll(240, {unnumbered(240, "S", CrunchyrollKind::Episode)});
    QCOMPARE(fixture.recorder.events, QStringList({"started B", "playing 210", "replaced"}));
}

void CrunchyrollPlaybackTrackerTests::stopKeepsTheReferenceAndResetForgetsIt() {
    Fixture fixture;
    fixture.Poll(0, 700);
    fixture.Poll(30, 730);
    fixture.tracker.Stop(StopReason::Unavailable, fixture.recorder);
    fixture.tracker.Stop(StopReason::Unavailable, fixture.recorder);
    fixture.Poll(60, 760);
    QCOMPARE(fixture.recorder.events,
             QStringList({"started A", "playing 30", "unavailable", "started A", "playing 60"}));

    fixture.recorder.events.clear();
    fixture.tracker.Reset();
    fixture.Poll(90, 790);
    QVERIFY(fixture.recorder.events.isEmpty());
}

void CrunchyrollPlaybackTrackerTests::candidateUsesTheOriginalNumbers() {
    const auto candidate = CandidateFor(Item(700));
    QVERIFY(candidate.has_value());
    QCOMPARE(candidate->title(), QStringLiteral("Frieren"));
    QCOMPARE(candidate->season(), 1);
    QCOMPARE(candidate->episode(), std::optional<int>(3));
    QCOMPARE(candidate->confidence(), 0.9);

    auto item = Item(700);
    item.episodeNumber = 0;
    QVERIFY(!CandidateFor(item).has_value());
    item = Item(700);
    item.kind = CrunchyrollKind::Movie;
    QVERIFY(!CandidateFor(item).has_value());
}

void CrunchyrollPlaybackTrackerTests::pausesAndSeeksAddNoTime() {
    PlaybackObservationService service(RecognitionPolicy(), {});
    Fixture fixture;
    fixture.recorder.next = &service;
    fixture.Poll(0, 700);
    // 90 s playing after the session starts at 30.
    for (int second = 30; second <= 120; second += 30) fixture.Poll(second, 700 + second);
    // 120 s stopped.
    for (int second = 150; second <= 210; second += 30) fixture.Poll(second, 820);
    fixture.Poll(240, 850);
    // Seek, then 60 s playing.
    fixture.Poll(270, 1200);
    fixture.Poll(300, 1230);
    fixture.Poll(330, 1260);

    QCOMPARE(service.accumulatedPlayback(fixture.recorder.sessions.first().id), std::chrono::seconds(150));
}

void CrunchyrollPlaybackTrackerTests::episodeCompletesAfterThreeMinutes() {
    int completed = 0;
    PlaybackObservationService service(
        RecognitionPolicy(), {.completed = [&](const PlaybackSession &, const EpisodeCandidate &) { ++completed; }});
    Fixture fixture;
    fixture.recorder.next = &service;
    for (int second = 0; second <= 180; second += 30) fixture.Poll(second, 700 + second);
    QCOMPARE(completed, 0);
    fixture.Poll(210, 910);
    QCOMPARE(completed, 1);
    fixture.Poll(240, 940);
    QCOMPARE(completed, 1);
}

QTEST_MAIN(CrunchyrollPlaybackTrackerTests)
#include "CrunchyrollPlaybackTrackerTests.moc"
