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
    void repeatedServerFailureIsLoggedOnce();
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
    void statusTellsWhatIsMissing_data();
    void statusTellsWhatIsMissing();
    void disablingEndsSessionsAndStopsRequests();
    void enablingAgainPollsAtOnce();
    void refusedAccountTokenNeedsLogin();
    void refusedServerTokenIsUnavailable();
    void newLoginForgetsThePreviousServer();
    void optionsRequestedWhenTheLoginEndsUseTheNewAccount();
    void usersOfThePreviousAccountAreNotReported();
    void optionsAskedTogetherShareOneServerRequest();
    void failedLoginMessageGoesAwayWhenTheAccountAnswers();
    void lateAnswerOfThePreviousAccountIsIgnored();
    void disconnectingStopsPollingAndForgetsTheServer();
    void applySettingsWhileDisabledMakesNoRequest();
    void changingTheServerEndsTheSessionsOfThePreviousOne();
    void failedSelectionIsReportedAsAWarning();
    void statusCallbackRunsOnlyOnChange();
    void remoteFieldsTakeTheirOptionsFromThePlugin();
    void loadsServersAsOptions();
    void loadsUsersOfTheServerOnScreen();
    void unknownServerIsDiscoveredBeforeItsUsers();
    void optionFailuresAreExplainedWithoutTokens_data();
    void optionFailuresAreExplainedWithoutTokens();
    void optionsLoadWhileTheAccountIsRefusedOrThePluginIsOff();
    void optionsOfThePreviousAccountAreNotReused();

private:
    /// Stores an account token, as if the login had been done before the application started.
    void Login();
    /// plex.tv lists the servers of the fixture and the server reports one session of user "1".
    void RouteServer();
    /// Observes "server-abc" for user "1" with the saved login.
    void StartPlugin(PlexPlugin &plugin);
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

void PlexPluginTests::repeatedServerFailureIsLoggedOnce() {
    secrets.secrets[{QStringLiteral("plex"), QStringLiteral("token")}] = QStringLiteral("account-token");
    http.route(ResourcesKey, {.status = 0});
    http.route(ResourcesKey, {.status = 0});
    http.route(ResourcesKey, {.status = 200, .body = "[]"});
    http.route(ResourcesKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-resources.json"))});
    http.route(ResourcesKey, {.status = 200, .body = "[]"});
    QStringList failures;
    auto deps = dependencies();
    deps.log = [&failures](const QString &line) {
        if (line.contains(QStringLiteral("selection failed"))) failures.append(line.section(QLatin1Char('='), -1));
    };
    PlexPlugin plugin(deps);
    const auto select = [&plugin] { plugin.selectServer(QStringLiteral("server-abc"), [](bool, const QString &) {}); };

    select();
    select();
    QCOMPARE(failures, QStringList{QStringLiteral("plex-tv-unavailable")});
    select();
    QCOMPARE(failures.size(), 2);
    select();
    select();
    QCOMPARE(failures, QStringList({"plex-tv-unavailable", "not-found", "not-found"}));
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

namespace {
QVariantMap settings(const QString &server = QStringLiteral("server-abc"), const QString &users = QStringLiteral("1")) {
    return {{PluginEnabledKey, true},
            {QStringLiteral("serverId"), server},
            {QStringLiteral("selectedUsers"), users},
            {QStringLiteral("pollSeconds"), 15}};
}
}

void PlexPluginTests::Login() {
    secrets.secrets[{QStringLiteral("plex"), QStringLiteral("token")}] = QStringLiteral("account-token");
    authentication = std::make_unique<PlexAuthentication>(PlexAuthenticationDependencies{
        .http = &http, .secrets = &secrets, .identity = {.clientIdentifier = QStringLiteral("client-123")},
        .openUrl = [](const QUrl &) { return true; },
        .schedule = [](int, std::function<void()> callback) { callback(); }});
}

void PlexPluginTests::RouteServer() {
    http.route(ResourcesKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-resources.json"))});
    http.route(SessionsKey, {.status = 200, .body = sessionsBody({episode(QStringLiteral("12"), QStringLiteral("1"), 1, 60)})});
}

void PlexPluginTests::StartPlugin(PlexPlugin &plugin) {
    plugin.ApplySettings(settings());
    plugin.SetEnabled(true);
    plugin.Observe(observer);
}

void PlexPluginTests::statusTellsWhatIsMissing_data() {
    QTest::addColumn<PluginStatusKind>("kind");
    QTest::addColumn<QString>("message");
    QTest::newRow("login") << PluginStatusKind::Connecting << "Waiting for the login in the browser";
    QTest::newRow("no account") << PluginStatusKind::ActionNeeded << "Connect your account";
    QTest::newRow("refused") << PluginStatusKind::ActionNeeded << "Sign in again";
    QTest::newRow("no server") << PluginStatusKind::ActionNeeded << "Choose a server";
    QTest::newRow("no users") << PluginStatusKind::ActionNeeded << "Choose the users";
    QTest::newRow("plex.tv down") << PluginStatusKind::Unavailable << "Plex servers could not be listed.";
    QTest::newRow("server gone") << PluginStatusKind::Unavailable << "The selected Plex server is no longer available.";
    QTest::newRow("server down") << PluginStatusKind::Unavailable << "The Plex server is unavailable.";
    QTest::newRow("no answer yet") << PluginStatusKind::Connecting << "Connecting";
    QTest::newRow("working") << PluginStatusKind::Ready << QString::fromUtf8("Connected · Living Room PMS");
}

void PlexPluginTests::statusTellsWhatIsMissing() {
    QFETCH(PluginStatusKind, kind);
    QFETCH(QString, message);
    const auto row = QString::fromLatin1(QTest::currentDataTag());
    if (row != QStringLiteral("no account") && row != QStringLiteral("login")) Login();
    if (row == QStringLiteral("refused")) http.route(ResourcesKey, {.status = 401});
    if (row == QStringLiteral("plex.tv down")) http.route(ResourcesKey, {.status = 0});
    if (row == QStringLiteral("server down")) http.route(SessionsKey, {.status = 500});
    // The last answer of a route repeats, so a failing plex.tv must not be followed by a good answer.
    if (!http.routes.contains(ResourcesKey)) RouteServer();
    http.hold = row == QStringLiteral("no answer yet") || row == QStringLiteral("login");
    PlexPlugin plugin(dependencies());

    plugin.ApplySettings(settings(row == QStringLiteral("no server")     ? QString()
                                  : row == QStringLiteral("server gone") ? QStringLiteral("server-old")
                                                                         : QStringLiteral("server-abc"),
                                  row == QStringLiteral("no users") ? QString() : QStringLiteral("1")));
    plugin.SetEnabled(true);
    plugin.Observe(observer);
    if (row == QStringLiteral("login")) authentication->ConnectAccount();

    QCOMPARE(plugin.Status(), (PluginStatus{kind, message}));
}

void PlexPluginTests::disablingEndsSessionsAndStopsRequests() {
    Login();
    RouteServer();
    QList<std::function<void()>> scheduled;
    PlexPlugin plugin(dependencies([&](int, std::function<void()> callback) { scheduled.append(std::move(callback)); }));
    StartPlugin(plugin);
    QCOMPARE(observer.started.size(), 1);
    http.hold = true;
    plugin.pollSessions();

    plugin.SetEnabled(false);
    const auto requests = http.requests.size();
    http.Release();
    for (const auto &work : std::exchange(scheduled, {})) work();
    plugin.pollSessions();

    QVERIFY(!plugin.IsEnabled());
    QCOMPARE(http.requests.size(), requests);
    QCOMPARE(observer.started.size(), 1);
    QCOMPARE(observer.stops.size(), 1);
    QCOMPARE(observer.stops.first().second, StopReason::Closed);
    QCOMPARE(authentication->State(), PluginAccountState::Connected);
}

void PlexPluginTests::enablingAgainPollsAtOnce() {
    Login();
    http.route(SessionsKey, {.status = 401});
    RouteServer();
    QList<int> delays;
    PlexPlugin plugin(dependencies([&](const int delay, std::function<void()>) { delays.append(delay); }));
    StartPlugin(plugin);
    QCOMPARE(delays.last(), PlexPlugin::UnauthorizedRetrySeconds * 1000);
    QVERIFY(observer.started.isEmpty());

    plugin.SetEnabled(true);
    QCOMPARE(observer.started.size(), 1);

    plugin.SetEnabled(false);
    plugin.SetEnabled(true);
    QCOMPARE(observer.started.size(), 2);
}

void PlexPluginTests::refusedAccountTokenNeedsLogin() {
    Login();
    http.route(ResourcesKey, {.status = 401});
    http.route(ResourcesKey, {.status = 401});
    RouteServer();
    std::function<void()> next;
    PlexPlugin plugin(dependencies([&](int, std::function<void()> callback) { next = std::move(callback); }));
    StartPlugin(plugin);
    QCOMPARE(authentication->State(), PluginAccountState::NeedsLogin);

    std::exchange(next, {})();

    QCOMPARE(authentication->State(), PluginAccountState::Connected);
    QCOMPARE(plugin.Status().kind, PluginStatusKind::Ready);
}

void PlexPluginTests::refusedServerTokenIsUnavailable() {
    Login();
    http.route(SessionsKey, {.status = 401});
    RouteServer();
    QList<int> delays;
    PlexPlugin plugin(dependencies([&](const int delay, std::function<void()>) { delays.append(delay); }));

    StartPlugin(plugin);

    QCOMPARE(authentication->State(), PluginAccountState::Connected);
    QCOMPARE(plugin.Status().kind, PluginStatusKind::Unavailable);
    QCOMPARE(delays.last(), 300000);
}

void PlexPluginTests::newLoginForgetsThePreviousServer() {
    Login();
    RouteServer();
    PlexPlugin plugin(dependencies());
    StartPlugin(plugin);
    http.route(QStringLiteral("POST https://plex.tv/api/v2/pins"),
               {.status = 201, .body = R"({"id":4242,"code":"abcd","expiresIn":1800})"});
    http.route(QStringLiteral("GET https://plex.tv/api/v2/pins/4242"),
               {.status = 200, .body = R"({"id":4242,"code":"abcd","authToken":"new-token"})"});
    // The new account sees the same server with another token.
    http.routes[ResourcesKey] = {{.status = 200,
                                  .body = PlexFixture(QStringLiteral("plex-resources.json"))
                                              .replace("server-access-token-xyz", "other-server-token")}};
    http.requests.clear();

    authentication->ConnectAccount();

    const auto afterLogin = http.requests.mid(2);
    QVERIFY(afterLogin.size() >= 2);
    QCOMPARE(afterLogin.first().url.host(), QStringLiteral("clients.plex.tv"));
    QCOMPARE(http.header(afterLogin.first(), "X-Plex-Token"), QByteArray("new-token"));
    for (const auto &request : afterLogin) {
        QVERIFY(http.header(request, "X-Plex-Token") != QByteArray("server-access-token-xyz"));
    }
    QCOMPARE(observer.stops.size(), 1);
    QCOMPARE(observer.started.size(), 2);
}

namespace {
const auto UsersKey = QStringLiteral("GET https://10-0-0-20.server-abc.plex.direct:32400/accounts");
}

void PlexPluginTests::optionsRequestedWhenTheLoginEndsUseTheNewAccount() {
    Login();
    RouteServer();
    http.route(UsersKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-users.json"))});
    PlexPlugin plugin(dependencies());
    StartPlugin(plugin);
    plugin.LoadOptions(QStringLiteral("serverId"), settings(), [](const PluginOptionsResult &) {});
    authentication->MarkNeedsLogin();
    http.route(QStringLiteral("POST https://plex.tv/api/v2/pins"),
               {.status = 201, .body = R"({"id":4242,"code":"abcd","expiresIn":1800})"});
    http.route(QStringLiteral("GET https://plex.tv/api/v2/pins/4242"),
               {.status = 200, .body = R"({"id":4242,"code":"abcd","authToken":"new-token"})"});
    http.routes[ResourcesKey] = {{.status = 200,
                                  .body = PlexFixture(QStringLiteral("plex-resources.json"))
                                              .replace("server-access-token-xyz", "other-server-token")}};
    http.requests.clear();
    // The settings page asks for the options as soon as it hears that the account is connected.
    QList<PluginOptionsResult> results;
    bool asked = false;
    plugin.SetStatusChangedCallback([&] {
        if (asked || authentication->State() != PluginAccountState::Connected) return;
        asked = true;
        // From here on the answers arrive later, as in the real network.
        http.hold = true;
        for (const auto *key : {"serverId", "selectedUsers"}) {
            plugin.LoadOptions(QString::fromLatin1(key), settings(),
                               [&](const PluginOptionsResult &result) { results.append(result); });
        }
    });

    authentication->ConnectAccount();
    while (!http.held.isEmpty()) http.Release();

    QCOMPARE(results.size(), 2);
    for (const auto &result : results) QVERIFY2(result.succeeded, qPrintable(result.safeMessage));
    for (const auto &request : http.requests) {
        QVERIFY(http.header(request, "X-Plex-Token") != QByteArray("server-access-token-xyz"));
    }
}

void PlexPluginTests::usersOfThePreviousAccountAreNotReported() {
    Login();
    RouteServer();
    http.route(UsersKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-users.json"))});
    PlexPlugin plugin(dependencies());
    StartPlugin(plugin);
    plugin.LoadOptions(QStringLiteral("serverId"), settings(), [](const PluginOptionsResult &) {});
    QList<PluginOptionsResult> results;
    http.hold = true;
    plugin.LoadOptions(QStringLiteral("selectedUsers"), settings(),
                       [&](const PluginOptionsResult &result) { results.append(result); });
    QString error;
    QVERIFY(authentication->DisconnectAccount(error));

    while (!http.held.isEmpty()) http.Release();

    QCOMPARE(results.size(), 1);
    QVERIFY(!results.first().succeeded);
    QVERIFY(results.first().options.isEmpty());
}

void PlexPluginTests::optionsAskedTogetherShareOneServerRequest() {
    Login();
    RouteServer();
    http.route(UsersKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-users.json"))});
    PlexPlugin plugin(dependencies());
    http.hold = true;
    QList<PluginOptionsResult> results;
    for (const auto *key : {"serverId", "selectedUsers"}) {
        plugin.LoadOptions(QString::fromLatin1(key), settings(),
                           [&](const PluginOptionsResult &result) { results.append(result); });
    }

    while (!http.held.isEmpty()) http.Release();

    QCOMPARE(results.size(), 2);
    for (const auto &result : results) QVERIFY2(result.succeeded, qPrintable(result.safeMessage));
    // One for the servers and one for the users.
    QCOMPARE(http.requests.size(), 2);
}

void PlexPluginTests::failedLoginMessageGoesAwayWhenTheAccountAnswers() {
    Login();
    RouteServer();
    PlexPlugin plugin(dependencies());
    http.route(QStringLiteral("POST https://plex.tv/api/v2/pins"), {.status = 500, .body = {}});
    authentication->ConnectAccount();
    QCOMPARE(authentication->State(), PluginAccountState::Connected);
    QVERIFY(!authentication->SafeMessage().isEmpty());

    plugin.LoadOptions(QStringLiteral("serverId"), settings(), [](const PluginOptionsResult &) {});

    QVERIFY2(authentication->SafeMessage().isEmpty(), qPrintable(authentication->SafeMessage()));
}

void PlexPluginTests::lateAnswerOfThePreviousAccountIsIgnored() {
    Login();
    RouteServer();
    http.hold = true;
    PlexPlugin plugin(dependencies());
    plugin.ApplySettings(settings());
    plugin.SetEnabled(true);
    QString error;

    QVERIFY(authentication->DisconnectAccount(error));
    http.Release();

    QVERIFY(!plugin.server().has_value());
    QCOMPARE(authentication->State(), PluginAccountState::Disconnected);
}

void PlexPluginTests::disconnectingStopsPollingAndForgetsTheServer() {
    Login();
    RouteServer();
    QList<std::function<void()>> scheduled;
    PlexPlugin plugin(dependencies([&](int, std::function<void()> callback) { scheduled.append(std::move(callback)); }));
    StartPlugin(plugin);
    const auto requests = http.requests.size();
    QString error;

    QVERIFY(authentication->DisconnectAccount(error));
    for (const auto &work : std::exchange(scheduled, {})) work();

    QCOMPARE(http.requests.size(), requests);
    QVERIFY(!plugin.server().has_value());
    QCOMPARE(observer.stops.size(), 1);
    QCOMPARE(plugin.Status(), (PluginStatus{PluginStatusKind::ActionNeeded, QStringLiteral("Connect your account")}));
}

void PlexPluginTests::applySettingsWhileDisabledMakesNoRequest() {
    Login();
    RouteServer();
    PlexPlugin plugin(dependencies());

    plugin.ApplySettings(settings());
    plugin.SetEnabled(false);
    plugin.Observe(observer);
    plugin.ApplySettings(settings(QStringLiteral("server-friend")));
    plugin.SetEnabled(false);

    QVERIFY(http.requests.isEmpty());
}

void PlexPluginTests::changingTheServerEndsTheSessionsOfThePreviousOne() {
    Login();
    RouteServer();
    PlexPlugin plugin(dependencies());
    StartPlugin(plugin);
    http.hold = true;

    // The new server is not known yet, and the previous one must not be observed meanwhile.
    plugin.ApplySettings(settings(QStringLiteral("server-friend")));
    plugin.SetEnabled(true);

    QCOMPARE(observer.stops.size(), 1);
    QVERIFY(!plugin.server().has_value());
}

void PlexPluginTests::failedSelectionIsReportedAsAWarning() {
    Login();
    http.route(ResourcesKey, {.status = 0});
    QStringList warnings;
    auto deps = dependencies();
    deps.warning = [&warnings](const QString &message) { warnings.append(message); };
    PlexPlugin plugin(deps);

    plugin.ApplySettings(settings());
    plugin.SetEnabled(true);

    QCOMPARE(warnings, QStringList{QStringLiteral("Plex servers could not be listed.")});
}

void PlexPluginTests::statusCallbackRunsOnlyOnChange() {
    Login();
    RouteServer();
    PlexPlugin plugin(dependencies());
    StartPlugin(plugin);
    int changes = 0;
    plugin.SetStatusChangedCallback([&changes] { ++changes; });

    plugin.pollSessions();
    QCOMPARE(changes, 0);
    plugin.SetEnabled(false);
    QCOMPARE(changes, 1);
    authentication->MarkNeedsLogin();
    QCOMPARE(changes, 2);
}

namespace {
const auto FriendUsersKey = QStringLiteral("GET https://relay.server-friend.plex.direct:8443/accounts");

PluginOptionsResult loadOptions(PlexPlugin &plugin, const QString &key, const QVariantMap &values = {}) {
    PluginOptionsResult result{.safeMessage = QStringLiteral("no answer")};
    plugin.LoadOptions(key, values, [&result](const PluginOptionsResult &value) { result = value; });
    return result;
}

QVariantMap onScreen(const QString &serverId) {
    return {{QStringLiteral("serverId"), serverId}};
}
}

void PlexPluginTests::remoteFieldsTakeTheirOptionsFromThePlugin() {
    PlexPlugin plugin(dependencies());
    const auto schema = plugin.SettingsSchema();

    QCOMPARE(schema.field(QStringLiteral("serverId"))->type, PluginSettingType::RemoteSelection);
    QCOMPARE(schema.field(QStringLiteral("selectedUsers"))->type, PluginSettingType::RemoteMultiSelection);
    QCOMPARE(schema.field(QStringLiteral("selectedUsers"))->dependsOn, QStringLiteral("serverId"));
    QCOMPARE(plugin.OptionsSource(), static_cast<IPluginOptionsSource *>(&plugin));
}

void PlexPluginTests::loadsServersAsOptions() {
    Login();
    RouteServer();
    PlexPlugin plugin(dependencies());

    const auto result = loadOptions(plugin, QStringLiteral("serverId"));

    QVERIFY(result.succeeded);
    QCOMPARE(result.options.size(), 2);
    QCOMPARE(result.options.at(0).value, QStringLiteral("server-abc"));
    QCOMPARE(result.options.at(0).label, QStringLiteral("Living Room PMS"));
    QCOMPARE(result.options.at(1).value, QStringLiteral("server-friend"));
}

void PlexPluginTests::loadsUsersOfTheServerOnScreen() {
    Login();
    RouteServer();
    http.route(FriendUsersKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-users.json"))});
    PlexPlugin plugin(dependencies());
    StartPlugin(plugin);

    const auto result = loadOptions(plugin, QStringLiteral("selectedUsers"), onScreen(QStringLiteral("server-friend")));

    QVERIFY(result.succeeded);
    QVERIFY(!result.options.isEmpty());
    QCOMPARE(http.requests.last().url.host(), QStringLiteral("relay.server-friend.plex.direct"));
    QCOMPARE(plugin.server()->clientIdentifier, QStringLiteral("server-abc"));
    QVERIFY(observer.stops.isEmpty());
}

void PlexPluginTests::unknownServerIsDiscoveredBeforeItsUsers() {
    Login();
    RouteServer();
    http.route(UsersKey, {.status = 200, .body = PlexFixture(QStringLiteral("plex-users.json"))});
    PlexPlugin plugin(dependencies());

    QVERIFY(loadOptions(plugin, QStringLiteral("selectedUsers"), onScreen(QStringLiteral("server-abc"))).succeeded);
    QCOMPARE(http.requests.size(), 2);
    QCOMPARE(http.requests.first().url.host(), QStringLiteral("clients.plex.tv"));

    // The list just loaded is enough for the next request.
    QVERIFY(loadOptions(plugin, QStringLiteral("selectedUsers"), onScreen(QStringLiteral("server-abc"))).succeeded);
    QCOMPARE(http.requests.size(), 3);
}

void PlexPluginTests::optionFailuresAreExplainedWithoutTokens_data() {
    QTest::addColumn<QString>("key");
    QTest::addColumn<QString>("server");
    QTest::addColumn<int>("plexTv");
    QTest::addColumn<int>("mediaServer");
    QTest::addColumn<QString>("message");
    const auto servers = QStringLiteral("serverId");
    const auto users = QStringLiteral("selectedUsers");
    const auto known = QStringLiteral("server-abc");
    QTest::newRow("no account") << servers << QString() << -1 << 200 << "Connect your Plex account first.";
    QTest::newRow("refused") << servers << QString() << 401 << 200 << "The Plex login is no longer valid.";
    QTest::newRow("offline") << servers << QString() << 0 << 200 << "plex.tv could not be reached.";
    QTest::newRow("users offline") << users << known << 0 << 200 << "plex.tv could not be reached.";
    QTest::newRow("no server chosen") << users << QString() << 200 << 200 << "Choose a server first.";
    QTest::newRow("missing server") << users << QStringLiteral("server-old") << 200 << 200
                                    << "The selected Plex server is no longer available.";
    QTest::newRow("server refused") << users << known << 200 << 401 << "Plex users could not be listed.";
    QTest::newRow("server offline") << users << known << 200 << 0 << "Plex users could not be listed.";
    QTest::newRow("unknown key") << QStringLiteral("other") << QString() << 200 << 200
                                 << "This setting has no options to load.";
}

void PlexPluginTests::optionFailuresAreExplainedWithoutTokens() {
    QFETCH(QString, key);
    QFETCH(QString, server);
    QFETCH(int, plexTv);
    QFETCH(int, mediaServer);
    QFETCH(QString, message);
    if (plexTv >= 0) {
        Login();
        http.route(ResourcesKey, {.status = plexTv, .body = PlexFixture(QStringLiteral("plex-resources.json"))});
    }
    http.route(UsersKey, {.status = mediaServer, .body = PlexFixture(QStringLiteral("plex-users.json"))});
    PlexPlugin plugin(dependencies());

    const auto result = loadOptions(plugin, key, onScreen(server));

    QVERIFY(!result.succeeded);
    QCOMPARE(result.safeMessage, message);
    QVERIFY(result.options.isEmpty());
}

void PlexPluginTests::optionsLoadWhileTheAccountIsRefusedOrThePluginIsOff() {
    Login();
    http.route(ResourcesKey, {.status = 401});
    RouteServer();
    PlexPlugin plugin(dependencies());
    plugin.SetEnabled(false);

    QVERIFY(!loadOptions(plugin, QStringLiteral("serverId")).succeeded);
    QCOMPARE(authentication->State(), PluginAccountState::NeedsLogin);
    QVERIFY(loadOptions(plugin, QStringLiteral("serverId")).succeeded);
    QCOMPARE(authentication->State(), PluginAccountState::Connected);
}

void PlexPluginTests::optionsOfThePreviousAccountAreNotReused() {
    Login();
    RouteServer();
    PlexPlugin plugin(dependencies());
    QVERIFY(loadOptions(plugin, QStringLiteral("serverId")).succeeded);
    QString error;
    QVERIFY(authentication->DisconnectAccount(error));
    const auto requests = http.requests.size();

    const auto result = loadOptions(plugin, QStringLiteral("selectedUsers"), onScreen(QStringLiteral("server-abc")));

    QVERIFY(!result.succeeded);
    QCOMPARE(http.requests.size(), requests);
}

QTEST_MAIN(PlexPluginTests)
#include "PlexPluginTests.moc"
