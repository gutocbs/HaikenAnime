#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "../../src/infrastructure/recognition/plex/PlexPlugin.h"
#include "PlexTestSupport.h"

namespace {
const auto ServerUri = QStringLiteral("https://10-0-0-20.server-abc.plex.direct:32400");
const auto SessionsKey = QStringLiteral("GET https://10-0-0-20.server-abc.plex.direct:32400/status/sessions");
const auto ResourcesKey = QStringLiteral("GET https://clients.plex.tv/api/v2/resources");
const QDateTime Start(QDate(2026, 10, 17), QTime(20, 0), QTimeZone::UTC);

PlexServer livingRoom() {
    return {.name = QStringLiteral("Living Room PMS"),
            .clientIdentifier = QStringLiteral("server-abc"),
            .accessToken = QStringLiteral("server-access-token-xyz"),
            .owned = true,
            .connections = {{.uri = QUrl(ServerUri), .local = true}}};
}

QByteArray sessionsBody(const QList<QJsonObject> &items) {
    QJsonArray metadata;
    for (const auto &item : items) metadata.append(item);
    return QJsonDocument(QJsonObject{{QStringLiteral("MediaContainer"),
                                      QJsonObject{{QStringLiteral("size"), metadata.size()},
                                                  {QStringLiteral("Metadata"), metadata}}}})
        .toJson(QJsonDocument::Compact);
}

QJsonObject episode(const QString &sessionKey, const QString &userId, const int number, const int offsetSeconds,
                    const QString &state = QStringLiteral("playing")) {
    return {{QStringLiteral("type"), QStringLiteral("episode")},
            {QStringLiteral("sessionKey"), sessionKey},
            {QStringLiteral("grandparentTitle"), QStringLiteral("One Piece")},
            {QStringLiteral("title"), QStringLiteral("Episode %1").arg(number)},
            {QStringLiteral("parentIndex"), 1},
            {QStringLiteral("index"), number},
            {QStringLiteral("viewOffset"), offsetSeconds * 1000},
            {QStringLiteral("User"), QJsonObject{{QStringLiteral("id"), userId}, {QStringLiteral("title"), userId}}},
            {QStringLiteral("Player"), QJsonObject{{QStringLiteral("machineIdentifier"), QStringLiteral("tv-") + userId},
                                                   {QStringLiteral("state"), state}}}};
}

/// A movie played by user "1", always on the same device.
QJsonObject movie(const QString &sessionKey, const QString &title) {
    auto item = episode(sessionKey, QStringLiteral("1"), 1, 60);
    for (const auto *key : {"grandparentTitle", "parentIndex", "index"}) item.remove(QLatin1String(key));
    item[QStringLiteral("type")] = QStringLiteral("movie");
    item[QStringLiteral("title")] = title;
    item[QStringLiteral("originalTitle")] = QStringLiteral("Kimi no Na wa.");
    item[QStringLiteral("duration")] = 6400000;
    return item;
}

class RecordingObserver final : public IPlaybackObserver {
public:
    void onSessionStarted(const PlaybackSession &session, const EpisodeCandidate &candidate) override {
        started.append(session);
        candidates.append(candidate);
    }
    void onSessionUpdated(const PlaybackSessionId &id, const PlaybackSnapshot &snapshot) override {
        updates.append({id.key(), snapshot});
    }
    void onSessionStopped(const PlaybackSessionId &id, const StopReason reason) override {
        stops.append({id.key(), reason});
    }
    void onSessionDetailsChanged(const PlaybackSessionId &, const EpisodeDetails &value) override {
        details.append(value);
    }

    QList<EpisodeDetails> details;

    QList<PlaybackSession> started;
    QList<EpisodeCandidate> candidates;
    QList<QPair<QString, PlaybackSnapshot>> updates;
    QList<QPair<QString, StopReason>> stops;
};
}

class PlexPluginTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void reportsOnlySelectedUsers();
    void preservesUserAndDeviceIdentityPerSession();
    void normalizesEpisodeCandidateFromMetadata();
    void repeatedPollsDoNotStartTheSameSessionTwice();
    void nextEpisodeInSameSessionStartsAgain();
    void pausedAndBufferingDoNotCountAsPlaying();
    void vanishedSessionStopsAsClosed();
    void deselectingUserStopsTheirSession();
    void unavailableServerStopsSessionsAndKeepsPolling();
    void singleTransientFailureKeepsSessionsObserved();
    void unauthorizedServerRediscoversAfterBackoff();
    void serverSelectionRetriesWhileUnavailable();
    void resumeRestartsPollingAfterStop();
    void pollIntervalIsCappedAtSixtySeconds();
    void noServerOrNoSelectedUsersMakesNoRequest();
    void observeSchedulesPollingAtConfiguredInterval();
    void stopCancelsPolling();
    void selectServerRediscoversWithAccountToken();
    void testConnectionReportsMissingLogin();
    void serverTokenNeverAppearsInLogs();
    void startedSessionCarriesEpisodeDetails();
    void startedSessionCarriesDisplayNames();
    void logsSessionLifecycleWithoutTokens();
    void logsUnchangedPollsOnlyOnce();
    void newerSessionOfSameEpisodeReplacesOlderOne();
    void sessionsListedTogetherKeepOnlyTheNewest();
    void differentDeviceOrEpisodeIsNotReplaced();
    void changedDetailsAreReportedOnce();
    void newEpisodeCarriesItsOwnDetails();
    void movieStartsAnUnnumberedSession();
    void twoMoviesOnTheSameDeviceAreTwoSessions();
    void reopenedMovieKeepsOnlyTheNewestSession();
    void seasonZeroCarriesTheEpisodeTitle();
    void otherMediaTypesAreIgnored();

private:
    PlexPluginDependencies dependencies(std::function<void(int, std::function<void()>)> schedule = {});

    FakePlexHttp http;
    FakeSecretStore secrets;
    std::unique_ptr<PlexApiClient> api;
    std::unique_ptr<PlexAuthentication> authentication;
    RecordingObserver observer;
    QDateTime now;
};

void PlexPluginTests::init() {
    http = FakePlexHttp();
    secrets = FakeSecretStore();
    api = std::make_unique<PlexApiClient>(http, PlexClientIdentity{.clientIdentifier = QStringLiteral("client-123")});
    authentication = std::make_unique<PlexAuthentication>(PlexAuthenticationDependencies{
        .http = &http, .secrets = &secrets, .identity = {.clientIdentifier = QStringLiteral("client-123")}});
    observer = RecordingObserver();
    now = Start;
}

PlexPluginDependencies PlexPluginTests::dependencies(std::function<void(int, std::function<void()>)> schedule) {
    return {.api = api.get(),
            .authentication = authentication.get(),
            .schedule = schedule ? std::move(schedule) : [](int, std::function<void()>) {},
            .clock = [this] { return now; }};
}

void PlexPluginTests::reportsOnlySelectedUsers() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60),
                                                                  episode(QStringLiteral("13"), QStringLiteral("7"), 5, 30)})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    QCOMPARE(observer.started.size(), 1);
    QCOMPARE(observer.started.first().userId, QStringLiteral("1"));
    QCOMPARE(observer.updates.size(), 1);
}

void PlexPluginTests::preservesUserAndDeviceIdentityPerSession() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60),
                                                                  episode(QStringLiteral("13"), QStringLiteral("7"), 5, 30)})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1"), QStringLiteral("7")});

    plugin.Observe(observer);

    QCOMPARE(observer.started.size(), 2);
    QCOMPARE(observer.started.at(0).id.key(), QStringLiteral("plex:server-abc:12"));
    QCOMPARE(observer.started.at(0).deviceId, QStringLiteral("tv-1"));
    QCOMPARE(observer.started.at(1).id.key(), QStringLiteral("plex:server-abc:13"));
    QCOMPARE(observer.started.at(1).userId, QStringLiteral("7"));
    QCOMPARE(observer.started.at(1).deviceId, QStringLiteral("tv-7"));
}

void PlexPluginTests::normalizesEpisodeCandidateFromMetadata() {
    http.route(SessionsKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-sessions.json"))});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    // The recorded answer also has a movie of the same user.
    QCOMPARE(observer.candidates.size(), 2);
    QCOMPARE(observer.candidates.at(1).title(), QStringLiteral("Some Movie"));
    const auto &candidate = observer.candidates.first();
    QCOMPARE(candidate.title(), QStringLiteral("One Piece"));
    QCOMPARE(candidate.season(), std::optional<int>(1));
    QCOMPARE(candidate.episode(), std::optional<int>(1));
    QVERIFY(!candidate.mediaId().has_value());
    QCOMPARE(candidate.confidence(), PlexPlugin::StructuredMetadataConfidence);
    QCOMPARE(observer.updates.first().second.position, std::chrono::seconds(61));
    QCOMPARE(observer.updates.first().second.observedAt, Start);
}

void PlexPluginTests::repeatedPollsDoNotStartTheSameSessionTwice() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 75)})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);
    now = Start.addSecs(15);
    plugin.pollSessions();
    plugin.pollSessions();

    QCOMPARE(observer.started.size(), 1);
    QCOMPARE(observer.updates.size(), 3);
    QVERIFY(observer.stops.isEmpty());
}

void PlexPluginTests::nextEpisodeInSameSessionStartsAgain() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 1400)})});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 2, 5)})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});
    plugin.Observe(observer);

    plugin.pollSessions();
    plugin.pollSessions();

    QCOMPARE(observer.started.size(), 2);
    QCOMPARE(observer.candidates.at(1).episode(), std::optional<int>(2));
    QVERIFY(observer.stops.isEmpty());
}

void PlexPluginTests::pausedAndBufferingDoNotCountAsPlaying() {
    http.route(SessionsKey, {.status = 200,
                             .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60, QStringLiteral("paused")),
                                                   episode(QStringLiteral("13"), QStringLiteral("1"), 2, 60, QStringLiteral("buffering")),
                                                   episode(QStringLiteral("14"), QStringLiteral("1"), 3, 60)})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    QCOMPARE(observer.updates.size(), 3);
    QCOMPARE(observer.updates.at(0).second.state, PlaybackState::Paused);
    QCOMPARE(observer.updates.at(1).second.state, PlaybackState::Paused);
    QCOMPARE(observer.updates.at(2).second.state, PlaybackState::Playing);
}

void PlexPluginTests::vanishedSessionStopsAsClosed() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});
    plugin.Observe(observer);

    plugin.pollSessions();
    plugin.pollSessions();
    plugin.pollSessions();

    QCOMPARE(observer.stops.size(), 1);
    QCOMPARE(observer.stops.first().first, QStringLiteral("plex:server-abc:12"));
    QCOMPARE(observer.stops.first().second, StopReason::Closed);
}

void PlexPluginTests::deselectingUserStopsTheirSession() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});
    plugin.Observe(observer);
    plugin.pollSessions();

    plugin.setSelectedUsers({QStringLiteral("7")});
    plugin.pollSessions();

    QCOMPARE(observer.stops.size(), 1);
    QCOMPARE(observer.started.size(), 1);
}

void PlexPluginTests::unavailableServerStopsSessionsAndKeepsPolling() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
    http.route(SessionsKey, {.status = 0});
    std::function<void()> next;
    PlexPlugin plugin(dependencies([&](int, std::function<void()> callback) { next = std::move(callback); }));
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});
    plugin.Observe(observer);

    std::exchange(next, {})();
    std::exchange(next, {})();
    QVERIFY(observer.stops.isEmpty());
    std::exchange(next, {})();

    QCOMPARE(observer.stops.size(), 1);
    QCOMPARE(observer.stops.first().second, StopReason::Unavailable);
    QVERIFY(!plugin.lastError().isEmpty());
    QVERIFY(next);
}

void PlexPluginTests::singleTransientFailureKeepsSessionsObserved() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
    http.route(SessionsKey, {.status = 0});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 90)})});
    std::function<void()> next;
    PlexPlugin plugin(dependencies([&](int, std::function<void()> callback) { next = std::move(callback); }));
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});
    plugin.Observe(observer);

    std::exchange(next, {})();
    std::exchange(next, {})();

    QVERIFY(observer.stops.isEmpty());
    QCOMPARE(observer.started.size(), 1);
}

void PlexPluginTests::unauthorizedServerRediscoversAfterBackoff() {
    secrets.secrets[{QStringLiteral("plex"), QStringLiteral("token")}] = QStringLiteral("account-token");
    http.route(SessionsKey, {.status = 401});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
    http.route(ResourcesKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-resources.json"))});
    QList<int> delays;
    std::function<void()> next;
    PlexPlugin plugin(dependencies([&](const int delay, std::function<void()> callback) {
        delays.append(delay);
        next = std::move(callback);
    }));
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);
    QVERIFY(!plugin.lastError().isEmpty());
    QVERIFY(!plugin.lastError().contains(QStringLiteral("server-access-token-xyz")));
    QCOMPARE(delays, QList<int>({PlexPlugin::UnauthorizedRetrySeconds * 1000}));
    std::exchange(next, {})();

    QCOMPARE(observer.started.size(), 1);
    QVERIFY(plugin.lastError().isEmpty());
}

void PlexPluginTests::serverSelectionRetriesWhileUnavailable() {
    secrets.secrets[{QStringLiteral("plex"), QStringLiteral("token")}] = QStringLiteral("account-token");
    http.route(ResourcesKey, {.status = 0});
    http.route(ResourcesKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-resources.json"))});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
    QStringList logs;
    std::function<void()> next;
    auto deps = dependencies([&](int, std::function<void()> callback) { next = std::move(callback); });
    deps.log = [&logs](const QString &message) { logs.append(message); };
    PlexPlugin plugin(deps);
    plugin.setSelectedUsers({QStringLiteral("1")});
    std::optional<bool> selected;
    plugin.selectServer(QStringLiteral("server-abc"), [&selected](const bool value, const QString &) { selected = value; });
    QVERIFY(!selected.value_or(true));

    plugin.Observe(observer);

    QCOMPARE(observer.started.size(), 1);
    QCOMPARE(plugin.server()->clientIdentifier, QStringLiteral("server-abc"));
    QVERIFY(logs.join(QStringLiteral(" | ")).contains(QStringLiteral("server")));
}

void PlexPluginTests::resumeRestartsPollingAfterStop() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});
    plugin.Observe(observer);
    plugin.Stop();
    QVERIFY(!plugin.isPolling());

    plugin.resume();

    QVERIFY(plugin.isPolling());
    QCOMPARE(observer.started.size(), 2);
}

void PlexPluginTests::pollIntervalIsCappedAtSixtySeconds() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({})});
    QList<int> delays;
    PlexPlugin plugin(dependencies([&delays](const int delay, std::function<void()>) { delays.append(delay); }));
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});
    plugin.setPollInterval(300);

    plugin.Observe(observer);

    QCOMPARE(delays, QList<int>({60000}));
    const auto schema = plugin.SettingsSchema();
    QCOMPARE(schema.field(QStringLiteral("pollSeconds"))->maximum, std::optional<double>(60));
}

void PlexPluginTests::noServerOrNoSelectedUsersMakesNoRequest() {
    PlexPlugin plugin(dependencies());
    plugin.Observe(observer);
    plugin.pollSessions();
    plugin.setServer(livingRoom());
    plugin.pollSessions();

    QVERIFY(http.requests.isEmpty());
}

void PlexPluginTests::observeSchedulesPollingAtConfiguredInterval() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({})});
    QList<int> delays;
    PlexPlugin plugin(dependencies([&delays](const int delay, std::function<void()>) { delays.append(delay); }));
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});
    plugin.setPollInterval(30);

    plugin.Observe(observer);

    QCOMPARE(http.requests.size(), 1);
    QCOMPARE(delays, QList<int>({30000}));
}

void PlexPluginTests::stopCancelsPolling() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
    std::function<void()> next;
    PlexPlugin plugin(dependencies([&next](int, std::function<void()> callback) { next = std::move(callback); }));
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});
    plugin.Observe(observer);

    plugin.Stop();
    const auto requests = http.requests.size();
    if (next) next();

    QCOMPARE(http.requests.size(), requests);
    QCOMPARE(observer.stops.size(), 1);
    QCOMPARE(observer.stops.first().second, StopReason::Closed);
}

void PlexPluginTests::selectServerRediscoversWithAccountToken() {
    secrets.secrets[{QStringLiteral("plex"), QStringLiteral("token")}] = QStringLiteral("account-token");
    http.route(ResourcesKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-resources.json"))});
    PlexPlugin plugin(dependencies());
    std::optional<bool> selected;

    plugin.selectServer(QStringLiteral("server-abc"), [&selected](const bool value, const QString &) { selected = value; });

    QVERIFY(selected.value_or(false));
    QCOMPARE(plugin.server()->clientIdentifier, QStringLiteral("server-abc"));
    QCOMPARE(http.header(http.requests.first(), "X-Plex-Token"), QByteArray("account-token"));

    plugin.selectServer(QStringLiteral("missing"), [&selected](const bool value, const QString &) { selected = value; });
    QVERIFY(!selected.value_or(true));
}

void PlexPluginTests::testConnectionReportsMissingLogin() {
    PlexPlugin plugin(dependencies());
    std::optional<ConnectionTestResult> result;

    plugin.TestConnection([&result](const ConnectionTestResult &value) { result = value; });

    QVERIFY(result.has_value());
    QVERIFY(!result->succeeded);
    QVERIFY(!result->safeMessage.isEmpty());
}

void PlexPluginTests::serverTokenNeverAppearsInLogs() {
    LogCapture logs;
    http.route(SessionsKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-sessions.json"))});
    http.route(SessionsKey, {.status = 401});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1"), QStringLiteral("7")});
    plugin.Observe(observer);
    plugin.pollSessions();
    plugin.pollSessions();

    QVERIFY(!logs.contains(QStringLiteral("server-access-token-xyz")));
    QVERIFY(!plugin.lastError().contains(QStringLiteral("server-access-token-xyz")));
}

void PlexPluginTests::startedSessionCarriesEpisodeDetails() {
    http.route(SessionsKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-sessions.json"))});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    const auto &details = observer.started.first().details;
    QCOMPARE(details.sourceTitle, QStringLiteral("One Piece"));
    QCOMPARE(details.title, QStringLiteral("Romance Dawn"));
    QCOMPARE(details.summary, QStringLiteral("Luffy sets sail."));
    QCOMPARE(details.durationSeconds, std::optional<int>(1440));
    QCOMPARE(details.airDate, std::optional<QDate>(QDate(1999, 10, 20)));
}

void PlexPluginTests::changedDetailsAreReportedOnce() {
    auto first = episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60);
    first.insert(QStringLiteral("summary"), QStringLiteral("A"));
    auto second = first;
    second.insert(QStringLiteral("summary"), QStringLiteral("B"));
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({first})});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({second})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);
    plugin.pollSessions();
    plugin.pollSessions();

    QCOMPARE(observer.details.size(), 1);
    QCOMPARE(observer.details.first().summary, QStringLiteral("B"));
    QCOMPARE(observer.started.size(), 1);
}

void PlexPluginTests::newEpisodeCarriesItsOwnDetails() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 1400)})});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 2, 5)})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);
    plugin.pollSessions();

    QCOMPARE(observer.started.size(), 2);
    QCOMPARE(observer.started.at(1).details.title, QStringLiteral("Episode 2"));
    QVERIFY(observer.details.isEmpty());
}

void PlexPluginTests::startedSessionCarriesDisplayNames() {
    http.route(SessionsKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-sessions.json"))});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    const auto &session = observer.started.first();
    QCOMPARE(session.userId, QStringLiteral("1"));
    QCOMPARE(session.userName, QStringLiteral("owner"));
    QCOMPARE(session.deviceId, QStringLiteral("tv-1"));
    QCOMPARE(session.deviceName, QStringLiteral("Living Room TV"));
}

void PlexPluginTests::logsSessionLifecycleWithoutTokens() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60,
                                                                         QStringLiteral("paused"))})});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({})});
    http.route(SessionsKey, {.status = 0});
    QStringList logs;
    auto deps = dependencies();
    deps.log = [&logs](const QString &message) { logs.append(message); };
    PlexPlugin plugin(deps);
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);
    plugin.pollSessions();
    plugin.pollSessions();

    const auto all = logs.join(QStringLiteral(" | "));
    QVERIFY2(all.contains(QStringLiteral("12")), qPrintable(all));
    QVERIFY2(all.contains(QStringLiteral("paused")), qPrintable(all));
    QVERIFY2(all.contains(QStringLiteral("started")), qPrintable(all));
    QVERIFY2(all.contains(QStringLiteral("stopped")), qPrintable(all));
    QVERIFY2(all.contains(QStringLiteral("unavailable")), qPrintable(all));
    QVERIFY(!all.contains(QStringLiteral("server-access-token-xyz")));
}

void PlexPluginTests::logsUnchangedPollsOnlyOnce() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
    QStringList logs;
    auto deps = dependencies();
    deps.log = [&logs](const QString &message) { logs.append(message); };
    PlexPlugin plugin(deps);
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);
    const auto afterFirst = logs.size();
    plugin.pollSessions();
    plugin.pollSessions();

    QVERIFY(afterFirst > 0);
    QCOMPARE(logs.size(), afterFirst);
}

void PlexPluginTests::newerSessionOfSameEpisodeReplacesOlderOne() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("11"), QStringLiteral("1"), 2, 60)})});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("11"), QStringLiteral("1"), 2, 60,
                                                                         QStringLiteral("paused")),
                                                                 episode(QStringLiteral("12"), QStringLiteral("1"), 2, 5)})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);
    plugin.pollSessions();
    plugin.pollSessions();

    QCOMPARE(observer.started.size(), 2);
    QCOMPARE(observer.started.at(1).id.key(), QStringLiteral("plex:server-abc:12"));
    QCOMPARE(observer.stops.size(), 1);
    QCOMPARE(observer.stops.first().first, QStringLiteral("plex:server-abc:11"));
    QCOMPARE(observer.stops.first().second, StopReason::Replaced);
}

void PlexPluginTests::sessionsListedTogetherKeepOnlyTheNewest() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 2, 5),
                                                                 episode(QStringLiteral("11"), QStringLiteral("1"), 2, 60,
                                                                         QStringLiteral("paused"))})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    QCOMPARE(observer.started.size(), 1);
    QCOMPARE(observer.started.first().id.key(), QStringLiteral("plex:server-abc:12"));
    QVERIFY(observer.stops.isEmpty());
}

void PlexPluginTests::differentDeviceOrEpisodeIsNotReplaced() {
    auto otherDevice = episode(QStringLiteral("12"), QStringLiteral("1"), 2, 5);
    otherDevice.insert(QStringLiteral("Player"), QJsonObject{{QStringLiteral("machineIdentifier"), QStringLiteral("phone")},
                                                             {QStringLiteral("state"), QStringLiteral("playing")}});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("11"), QStringLiteral("1"), 2, 60),
                                                                 otherDevice,
                                                                 episode(QStringLiteral("13"), QStringLiteral("1"), 3, 5)})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    QCOMPARE(observer.started.size(), 3);
    QVERIFY(observer.stops.isEmpty());
}

void PlexPluginTests::movieStartsAnUnnumberedSession() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({movie(QStringLiteral("12"), QStringLiteral("Your Name"))})});
    QStringList logs;
    auto deps = dependencies();
    deps.log = [&logs](const QString &message) { logs.append(message); };
    PlexPlugin plugin(deps);
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    QCOMPARE(observer.candidates.size(), 1);
    const auto &candidate = observer.candidates.first();
    QCOMPARE(candidate.title(), QStringLiteral("Your Name"));
    QCOMPARE(candidate.specificTitles(), QStringList{QStringLiteral("Kimi no Na wa.")});
    QVERIFY(candidate.isMovie());
    QVERIFY(!candidate.episode().has_value());
    QCOMPARE(observer.started.first().details.durationSeconds, std::optional<int>(6400));
    QCOMPARE(observer.started.first().details.sourceTitle, QStringLiteral("Your Name"));
    QVERIFY2(logs.join(QLatin1Char('|')).contains(QStringLiteral("duration=6400s")), qPrintable(logs.join(QLatin1Char('|'))));
}

void PlexPluginTests::twoMoviesOnTheSameDeviceAreTwoSessions() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({movie(QStringLiteral("12"), QStringLiteral("Your Name")),
                                                                  movie(QStringLiteral("13"), QStringLiteral("Akira"))})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    QCOMPARE(observer.started.size(), 2);
}

void PlexPluginTests::reopenedMovieKeepsOnlyTheNewestSession() {
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({movie(QStringLiteral("12"), QStringLiteral("Akira")),
                                                                  movie(QStringLiteral("13"), QStringLiteral("Akira"))})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    QCOMPARE(observer.started.size(), 1);
    QCOMPARE(observer.started.first().id.key(), QStringLiteral("plex:server-abc:13"));
}

void PlexPluginTests::seasonZeroCarriesTheEpisodeTitle() {
    auto special = episode(QStringLiteral("12"), QStringLiteral("1"), 5, 60);
    special[QStringLiteral("parentIndex")] = 0;
    auto unnumbered = episode(QStringLiteral("13"), QStringLiteral("1"), 6, 60);
    unnumbered.remove(QStringLiteral("index"));
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({special, unnumbered})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    QCOMPARE(observer.candidates.size(), 2);
    QCOMPARE(observer.candidates.at(0).season(), std::optional<int>(0));
    QCOMPARE(observer.candidates.at(0).specificTitles(), QStringList{QStringLiteral("Episode 5")});
    QVERIFY(!observer.candidates.at(1).episode().has_value());
    QCOMPARE(observer.candidates.at(1).specificTitles(), QStringList{QStringLiteral("Episode 6")});
}

void PlexPluginTests::otherMediaTypesAreIgnored() {
    auto track = movie(QStringLiteral("12"), QStringLiteral("Song"));
    track[QStringLiteral("type")] = QStringLiteral("track");
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({track})});
    PlexPlugin plugin(dependencies());
    plugin.setServer(livingRoom());
    plugin.setSelectedUsers({QStringLiteral("1")});

    plugin.Observe(observer);

    QVERIFY(observer.started.isEmpty());
}

QTEST_MAIN(PlexPluginTests)
#include "PlexPluginTests.moc"
