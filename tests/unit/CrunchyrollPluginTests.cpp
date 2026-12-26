#include <QtTest>

#include <memory>

#include "../../src/infrastructure/recognition/crunchyroll/CrunchyrollPlugin.h"
#include "CrunchyrollTestSupport.h"

namespace {
const QDateTime Start(QDate(2026, 12, 25), QTime(20, 0), QTimeZone::UTC);

CrunchyrollHistory HistoryAt(const int playhead, const int playedAt = -3600) {
    return {.items = {{.contentId = QStringLiteral("A"),
                       .kind = CrunchyrollKind::Episode,
                       .seriesTitle = QStringLiteral("Frieren"),
                       .title = QStringLiteral("Episode"),
                       .episodeNumber = 3,
                       .playheadSeconds = playhead,
                       .datePlayed = Start.addSecs(playedAt)}},
            .session = std::nullopt};
}

class Recorder final : public IPlaybackObserver {
public:
    void onSessionStarted(const PlaybackSession &, const EpisodeCandidate &) override { events.append("started"); }
    void onSessionUpdated(const PlaybackSessionId &, const PlaybackSnapshot &snapshot) override {
        events.append(snapshot.state == PlaybackState::Playing ? "playing" : "paused");
    }
    void onSessionStopped(const PlaybackSessionId &, const StopReason reason) override {
        events.append(reason == StopReason::Unavailable ? "unavailable" : "closed");
    }

    QStringList events;
};

struct Fixture {
    /// Starts with a saved login, observed but not enabled yet.
    explicit Fixture(const bool connected = true) {
        if (connected) Login();
        plugin.Observe(recorder);
        bridge.requests.clear();
    }

    void Login(const CrunchyrollLogin &login = LoginFor()) {
        account.ConnectAccount();
        bridge.AnswerLogin(CrunchyrollError::None, login);
    }
    void Resumed() { bridge.AnswerResume(CrunchyrollError::None, LoginFor()); }
    void Answer(const int playhead) { bridge.AnswerHistory(CrunchyrollError::None, HistoryAt(playhead)); }
    void Fail(const CrunchyrollError error) { bridge.AnswerHistory(error); }
    /// Runs the latest scheduled work after its delay.
    void Elapse() {
        const auto work = scheduled.takeLast();
        now = now.addMSecs(work.first);
        work.second();
    }
    [[nodiscard]] int Delay() const { return scheduled.isEmpty() ? -1 : scheduled.last().first; }
    /// A session being observed, with the next poll scheduled.
    void Observe() {
        plugin.SetEnabled(true);
        Resumed();
        Answer(700);
        Elapse();
        Answer(730);
        recorder.events.clear();
    }

    FakeCrunchyrollBridge bridge;
    MemorySecretStore secrets;
    CrunchyrollAccount account{bridge, secrets};
    QDateTime now = Start;
    QList<QPair<int, std::function<void()>>> scheduled;
    QStringList log;
    Recorder recorder;
    CrunchyrollPlugin plugin{{.bridge = &bridge,
                              .account = &account,
                              .schedule = [this](const int delay, std::function<void()> work) {
                                  scheduled.append({delay, std::move(work)});
                              },
                              .clock = [this] { return now; },
                              .log = [this](const QString &line) { log.append(line); }}};
};
}

class CrunchyrollPluginTests final : public QObject {
    Q_OBJECT

private slots:
    void declaresItsSettings();
    void disabledPluginMakesNoRequest();
    void withoutLoginMakesNoRequest();
    void enabledPluginResumesThenPolls();
    void pollIntervalIsBounded();
    void onlyOnePollAtATime();
    void networkFailuresBackOffAndEndTheSession();
    void successRestoresTheInterval();
    void refusalWaits_data();
    void refusalWaits();
    void unauthorizedIsRetriedOnceThenNeedsLogin();
    void otherProfileStopsPolling();
    void changedFormatIsReported();
    void emptyHistoryAfterItemsIsInvalid();
    void crashedBridgeRestartsWithLimit();
    void savingRetriesAfterTooManyCrashes();
    void restartedBridgeIsResumed();
    void missingBridgeStopsPolling();
    void renewedTokenIsStored();
    void newLoginStartsFromANewReference();
    void loginWhileDisabledEndsTheBridge();
    void disablingDoesNotCloseTheLoginWindow();
    void disconnectIgnoresTheLateHistory();
    void disablingEndsTheSession();
    void stopIgnoresPendingAnswers();
    void connectionTestReportsTheProfileWithoutEvents();
    void connectionTestExplainsFailures();
    void connectionTestAlwaysCompletes();
    void disablingCompletesTheConnectionTest();
    void anotherConnectionTestInterruptsTheFirst();
    void connectionTestRestartsStoppedPolling();
    void logTellsWhetherThePluginObserves();
    void logShowsWhatEachPollSaw();
    void logNeverContainsSecrets();
    void statusFollowsTheAccount_data();
    void statusFollowsTheAccount();
    void accountChangesReachTheStatusCallback();
    void switchingReachesTheStatusCallbackOnce();
    void applySettingsChangesTheInterval();
};

void CrunchyrollPluginTests::declaresItsSettings() {
    Fixture fixture;
    const auto schema = fixture.plugin.SettingsSchema();

    QCOMPARE(fixture.plugin.Id(), QStringLiteral("crunchyroll"));
    QCOMPARE(fixture.plugin.DisplayName(), QStringLiteral("Crunchyroll"));
    QCOMPARE(fixture.plugin.Account(), static_cast<IPluginAccount *>(&fixture.account));
    QVERIFY(fixture.plugin.OptionsSource() == nullptr);
    QCOMPARE(schema.pluginId, fixture.plugin.Id());
    QCOMPARE(schema.fields.size(), 2);
    QCOMPARE(schema.field("enabled")->defaultValue, QVariant(true));
    QCOMPARE(schema.field("pollSeconds")->defaultValue, QVariant(30));
    QCOMPARE(schema.field("pollSeconds")->minimum, 15.0);
    QCOMPARE(schema.field("pollSeconds")->maximum, 60.0);
}

void CrunchyrollPluginTests::disabledPluginMakesNoRequest() {
    Fixture fixture;

    QVERIFY(fixture.bridge.requests.isEmpty());
    QVERIFY(fixture.scheduled.isEmpty());
}

void CrunchyrollPluginTests::withoutLoginMakesNoRequest() {
    Fixture fixture(false);
    fixture.plugin.SetEnabled(true);

    QVERIFY(fixture.bridge.requests.isEmpty());
    QCOMPARE(fixture.account.State(), PluginAccountState::Disconnected);
}

void CrunchyrollPluginTests::enabledPluginResumesThenPolls() {
    Fixture fixture;
    fixture.plugin.SetEnabled(true);
    QCOMPARE(fixture.bridge.requests, QStringList{"resume"});
    fixture.Resumed();
    QCOMPARE(fixture.bridge.requests, QStringList({"resume", "history"}));
    fixture.Answer(700);
    QCOMPARE(fixture.Delay(), 30000);
    QVERIFY(fixture.recorder.events.isEmpty());

    fixture.Elapse();
    fixture.Answer(730);
    QCOMPARE(fixture.bridge.requests, QStringList({"resume", "history", "history"}));
    QCOMPARE(fixture.recorder.events, QStringList({"started", "playing"}));
}

void CrunchyrollPluginTests::pollIntervalIsBounded() {
    for (const auto &[requested, expected] : {std::pair{1, 15000}, {45, 45000}, {600, 60000}}) {
        Fixture fixture;
        fixture.plugin.SetPollInterval(requested);
        fixture.plugin.SetEnabled(true);
        fixture.Resumed();
        fixture.Answer(700);
        QCOMPARE(fixture.Delay(), expected);
    }
}

void CrunchyrollPluginTests::onlyOnePollAtATime() {
    Fixture fixture;
    fixture.plugin.SetEnabled(true);
    fixture.plugin.SetEnabled(true);
    QCOMPARE(fixture.bridge.resumes.size(), 1);
    fixture.Resumed();
    fixture.plugin.SetEnabled(true);
    QCOMPARE(fixture.bridge.histories.size(), 1);
    fixture.Answer(700);

    // Saving while waiting polls at once, and the older timer does nothing.
    const auto older = fixture.scheduled.takeLast().second;
    fixture.plugin.SetEnabled(true);
    older();
    QCOMPARE(fixture.bridge.histories.size(), 1);
}

void CrunchyrollPluginTests::networkFailuresBackOffAndEndTheSession() {
    Fixture fixture;
    fixture.Observe();
    QList<int> delays;
    for (int failure = 1; failure <= 5; ++failure) {
        fixture.Elapse();
        fixture.Fail(CrunchyrollError::Network);
        delays.append(fixture.Delay());
        QCOMPARE(fixture.recorder.events, failure < 3 ? QStringList() : QStringList{"unavailable"});
        QCOMPARE(fixture.account.State(),
                 failure < 3 ? PluginAccountState::Connected : PluginAccountState::Unavailable);
    }

    QCOMPARE(delays, QList({60000, 120000, 240000, 300000, 300000}));
    QVERIFY(!fixture.account.SafeMessage().isEmpty());
}

void CrunchyrollPluginTests::successRestoresTheInterval() {
    Fixture fixture;
    fixture.Observe();
    for (int failure = 0; failure < 3; ++failure) {
        fixture.Elapse();
        fixture.Fail(CrunchyrollError::Network);
    }
    fixture.Elapse();
    fixture.Answer(760);

    QCOMPARE(fixture.Delay(), 30000);
    QCOMPARE(fixture.account.State(), PluginAccountState::Connected);
    QVERIFY(fixture.account.SafeMessage().isEmpty());
    fixture.Elapse();
    fixture.Fail(CrunchyrollError::Network);
    QCOMPARE(fixture.Delay(), 60000);
}

void CrunchyrollPluginTests::refusalWaits_data() {
    QTest::addColumn<CrunchyrollError>("error");
    QTest::addColumn<int>("delay");
    QTest::newRow("rateLimitWaitsFiveMinutes") << CrunchyrollError::RateLimited << 300000;
    QTest::newRow("blockWaitsFifteenMinutes") << CrunchyrollError::Blocked << 900000;
}

void CrunchyrollPluginTests::refusalWaits() {
    QFETCH(CrunchyrollError, error);
    QFETCH(int, delay);
    Fixture fixture;
    fixture.Observe();
    fixture.Elapse();
    fixture.Fail(error);

    QCOMPARE(fixture.recorder.events, QStringList{"unavailable"});
    QCOMPARE(fixture.account.State(), PluginAccountState::Unavailable);
    QCOMPARE(fixture.Delay(), delay);
}

void CrunchyrollPluginTests::unauthorizedIsRetriedOnceThenNeedsLogin() {
    Fixture fixture;
    fixture.Observe();
    fixture.Elapse();
    fixture.Fail(CrunchyrollError::Unauthorized);
    QCOMPARE(fixture.Delay(), 60000);
    QCOMPARE(fixture.account.State(), PluginAccountState::Connected);

    fixture.Elapse();
    QCOMPARE(fixture.bridge.requests.last(), QStringLiteral("resume"));
    fixture.bridge.AnswerResume(CrunchyrollError::Unauthorized);

    QCOMPARE(fixture.account.State(), PluginAccountState::NeedsLogin);
    QCOMPARE(fixture.recorder.events, QStringList{"unavailable"});
    QVERIFY(fixture.scheduled.isEmpty());
    QVERIFY(fixture.account.hasSavedSession());
}

void CrunchyrollPluginTests::otherProfileStopsPolling() {
    Fixture fixture;
    fixture.plugin.SetEnabled(true);
    fixture.bridge.AnswerResume(CrunchyrollError::None, LoginFor("private-token", "other-profile"));

    QCOMPARE(fixture.account.State(), PluginAccountState::NeedsLogin);
    QVERIFY(fixture.bridge.histories.isEmpty());
    QVERIFY(fixture.scheduled.isEmpty());
}

void CrunchyrollPluginTests::changedFormatIsReported() {
    Fixture fixture;
    fixture.Observe();
    for (int failure = 1; failure <= 2; ++failure) {
        fixture.Elapse();
        fixture.Fail(CrunchyrollError::InvalidResponse);
        QCOMPARE(fixture.Delay(), 30000);
        QVERIFY(fixture.recorder.events.isEmpty());
    }
    fixture.Elapse();
    fixture.Fail(CrunchyrollError::InvalidResponse);

    QCOMPARE(fixture.Delay(), 1800000);
    QCOMPARE(fixture.recorder.events, QStringList{"unavailable"});
    QCOMPARE(fixture.account.State(), PluginAccountState::Unavailable);
    QCOMPARE(fixture.account.SafeMessage(), CrunchyrollAccount::MessageFor(CrunchyrollError::InvalidResponse));
}

void CrunchyrollPluginTests::emptyHistoryAfterItemsIsInvalid() {
    Fixture fixture;
    fixture.plugin.SetEnabled(true);
    fixture.Resumed();
    for (int poll = 0; poll < 4; ++poll) {
        fixture.bridge.AnswerHistory(CrunchyrollError::None);
        QCOMPARE(fixture.Delay(), 30000);
        fixture.Elapse();
    }
    QCOMPARE(fixture.account.State(), PluginAccountState::Connected);
    fixture.Answer(700);
    for (int poll = 0; poll < 3; ++poll) {
        fixture.Elapse();
        fixture.bridge.AnswerHistory(CrunchyrollError::None);
    }

    QCOMPARE(fixture.Delay(), 1800000);
    QCOMPARE(fixture.account.State(), PluginAccountState::Unavailable);
}

void CrunchyrollPluginTests::crashedBridgeRestartsWithLimit() {
    Fixture fixture;
    fixture.Observe();
    fixture.Elapse();
    for (const int delay : {5000, 30000, 120000}) {
        fixture.Fail(CrunchyrollError::BridgeCrashed);
        QCOMPARE(fixture.Delay(), delay);
        QCOMPARE(fixture.account.State(), PluginAccountState::Connected);
        fixture.Elapse();
        QCOMPARE(fixture.bridge.requests.last(), QStringLiteral("resume"));
        fixture.Resumed();
    }
    fixture.Fail(CrunchyrollError::BridgeCrashed);

    QVERIFY(fixture.scheduled.isEmpty());
    QCOMPARE(fixture.account.State(), PluginAccountState::Unavailable);
    QCOMPARE(fixture.recorder.events, QStringList{"unavailable"});
}

void CrunchyrollPluginTests::savingRetriesAfterTooManyCrashes() {
    Fixture fixture;
    fixture.Observe();
    fixture.Elapse();
    for (int crash = 0; crash < 3; ++crash) {
        fixture.Fail(CrunchyrollError::BridgeCrashed);
        fixture.Elapse();
        fixture.Resumed();
    }
    fixture.Fail(CrunchyrollError::BridgeCrashed);

    fixture.plugin.SetEnabled(true);
    fixture.Resumed();
    QCOMPARE(fixture.account.State(), PluginAccountState::Connected);
    fixture.Fail(CrunchyrollError::BridgeCrashed);
    QCOMPARE(fixture.Delay(), 5000);

    // Crashes far apart do not add up.
    fixture.now = fixture.now.addSecs(601);
    fixture.Elapse();
    fixture.Resumed();
    fixture.Fail(CrunchyrollError::BridgeCrashed);
    QCOMPARE(fixture.Delay(), 5000);
}

void CrunchyrollPluginTests::restartedBridgeIsResumed() {
    // The bridge crashed between two polls: the new process does not know the login.
    Fixture fixture;
    fixture.Observe();
    fixture.Elapse();
    fixture.Fail(CrunchyrollError::NotAuthenticated);
    QCOMPARE(fixture.Delay(), 5000);
    fixture.Elapse();

    QCOMPARE(fixture.bridge.requests.last(), QStringLiteral("resume"));
    QVERIFY(fixture.recorder.events.isEmpty());
}

void CrunchyrollPluginTests::missingBridgeStopsPolling() {
    Fixture fixture;
    fixture.plugin.SetEnabled(true);
    fixture.bridge.AnswerResume(CrunchyrollError::BridgeMissing);

    QCOMPARE(fixture.account.State(), PluginAccountState::Unavailable);
    QCOMPARE(fixture.account.SafeMessage(), CrunchyrollAccount::MessageFor(CrunchyrollError::BridgeMissing));
    QVERIFY(fixture.scheduled.isEmpty());
}

void CrunchyrollPluginTests::renewedTokenIsStored() {
    Fixture fixture;
    fixture.plugin.SetEnabled(true);
    fixture.Resumed();
    auto history = HistoryAt(700);
    history.session = CrunchyrollSession{.token = "renewed-token", .deviceId = "private-device"};
    fixture.bridge.AnswerHistory(CrunchyrollError::None, history);

    QVERIFY(fixture.secrets.values.value("crunchyroll/session").contains("renewed-token"));
}

void CrunchyrollPluginTests::newLoginStartsFromANewReference() {
    Fixture fixture;
    fixture.Observe();
    const auto olderPoll = fixture.scheduled.takeLast().second;
    fixture.Login(LoginFor("other-token", "other-profile", "Bia"));
    olderPoll();
    QCOMPARE(fixture.recorder.events, QStringList{"closed"});
    QCOMPARE(fixture.bridge.histories.size(), 0);

    fixture.bridge.AnswerResume(CrunchyrollError::None, LoginFor("other-token", "other-profile", "Bia"));
    fixture.bridge.AnswerHistory(CrunchyrollError::None, HistoryAt(1200));

    QCOMPARE(fixture.recorder.events, QStringList{"closed"});
}

void CrunchyrollPluginTests::loginWhileDisabledEndsTheBridge() {
    Fixture fixture(false);
    fixture.Login();

    QCOMPARE(fixture.bridge.requests, QStringList({"login", "shutdown"}));
    QCOMPARE(fixture.account.State(), PluginAccountState::Connected);
}

void CrunchyrollPluginTests::disablingDoesNotCloseTheLoginWindow() {
    Fixture fixture;
    fixture.Observe();
    fixture.account.ConnectAccount();
    fixture.bridge.requests.clear();

    fixture.plugin.SetEnabled(false);
    QVERIFY(fixture.bridge.requests.isEmpty());
    fixture.bridge.AnswerLogin(CrunchyrollError::None, LoginFor());
    QCOMPARE(fixture.bridge.requests, QStringList{"shutdown"});
}

void CrunchyrollPluginTests::disconnectIgnoresTheLateHistory() {
    Fixture fixture;
    fixture.Observe();
    fixture.Elapse();
    QString error;
    QVERIFY(fixture.account.DisconnectAccount(error));
    auto late = HistoryAt(760);
    late.session = CrunchyrollSession{.token = "renewed-token", .deviceId = "private-device"};
    fixture.bridge.AnswerHistory(CrunchyrollError::None, late);

    QCOMPARE(fixture.recorder.events, QStringList{"closed"});
    QVERIFY(fixture.secrets.values.isEmpty());
    QCOMPARE(fixture.account.State(), PluginAccountState::Disconnected);
    QVERIFY(fixture.scheduled.isEmpty());
}

void CrunchyrollPluginTests::disablingEndsTheSession() {
    Fixture fixture;
    fixture.Observe();
    fixture.bridge.requests.clear();
    fixture.plugin.SetEnabled(false);
    fixture.Elapse();

    QCOMPARE(fixture.recorder.events, QStringList{"closed"});
    QCOMPARE(fixture.bridge.requests, QStringList{"shutdown"});
}

void CrunchyrollPluginTests::stopIgnoresPendingAnswers() {
    Fixture fixture;
    fixture.Observe();
    fixture.Elapse();
    fixture.plugin.Stop();
    QCOMPARE(fixture.recorder.events, QStringList{"closed"});
    QCOMPARE(fixture.bridge.requests.last(), QStringLiteral("shutdown"));

    fixture.plugin.Stop();
    fixture.Answer(760);
    fixture.Login();
    fixture.plugin.SetEnabled(true);

    QCOMPARE(fixture.recorder.events, QStringList{"closed"});
    QVERIFY(fixture.scheduled.isEmpty());
    QVERIFY(fixture.bridge.resumes.isEmpty());
}

void CrunchyrollPluginTests::connectionTestReportsTheProfileWithoutEvents() {
    Fixture fixture;
    fixture.Observe();
    QList<ConnectionTestResult> results;
    fixture.plugin.TestConnection([&](const ConnectionTestResult &result) { results.append(result); });
    fixture.bridge.AnswerHistory(CrunchyrollError::None, HistoryAt(760));

    QCOMPARE(results.size(), 1);
    QVERIFY(results.first().succeeded);
    QCOMPARE(results.first().safeMessage, QStringLiteral("Connected to Crunchyroll as Ana."));
    QVERIFY(fixture.recorder.events.isEmpty());

    // The reference did not move either: the next poll still sees the advance.
    fixture.Elapse();
    fixture.Answer(760);
    QCOMPARE(fixture.recorder.events, QStringList{"playing"});
}

void CrunchyrollPluginTests::connectionTestExplainsFailures() {
    Fixture fixture(false);
    QList<ConnectionTestResult> results;
    const auto record = [&](const ConnectionTestResult &result) { results.append(result); };
    fixture.plugin.TestConnection(record);
    QCOMPARE(results.size(), 1);
    QCOMPARE(results.last().safeMessage, QStringLiteral("Connect your Crunchyroll account first."));

    fixture.Login();
    fixture.bridge.requests.clear();
    fixture.plugin.TestConnection(record);
    fixture.bridge.AnswerResume(CrunchyrollError::Network);
    QCOMPARE(results.size(), 2);
    QVERIFY(!results.last().succeeded);
    QCOMPARE(results.last().safeMessage, CrunchyrollAccount::MessageFor(CrunchyrollError::Network));
    // Disabled: the bridge ran only for the test.
    QCOMPARE(fixture.bridge.requests, QStringList({"resume", "shutdown"}));
}

void CrunchyrollPluginTests::connectionTestAlwaysCompletes() {
    Fixture fixture;
    int completed = 0;
    fixture.plugin.TestConnection([&](const ConnectionTestResult &) { ++completed; });
    QString error;
    QVERIFY(fixture.account.DisconnectAccount(error));
    QCOMPARE(completed, 1);

    fixture.bridge.AnswerResume(CrunchyrollError::None, LoginFor());
    QCOMPARE(completed, 1);
}

void CrunchyrollPluginTests::disablingCompletesTheConnectionTest() {
    Fixture fixture;
    fixture.Observe();
    int completed = 0;
    fixture.plugin.TestConnection([&](const ConnectionTestResult &) { ++completed; });
    fixture.plugin.SetEnabled(false);

    QCOMPARE(completed, 1);
}

void CrunchyrollPluginTests::anotherConnectionTestInterruptsTheFirst() {
    Fixture fixture;
    fixture.Observe();
    QList<ConnectionTestResult> first;
    QList<ConnectionTestResult> second;
    fixture.plugin.TestConnection([&](const ConnectionTestResult &result) { first.append(result); });
    fixture.plugin.TestConnection([&](const ConnectionTestResult &result) { second.append(result); });

    QCOMPARE(first.size(), 1);
    QVERIFY(!first.first().succeeded);
    QCOMPARE(first.first().safeMessage, QStringLiteral("The connection test was interrupted."));
    QVERIFY(second.isEmpty());

    fixture.Answer(730);
    fixture.Answer(730);
    QCOMPARE(first.size(), 1);
    QCOMPARE(second.size(), 1);
    QVERIFY(second.first().succeeded);
}

void CrunchyrollPluginTests::connectionTestRestartsStoppedPolling() {
    Fixture fixture;
    fixture.plugin.SetEnabled(true);
    fixture.bridge.AnswerResume(CrunchyrollError::BridgeMissing);
    fixture.plugin.TestConnection([](const ConnectionTestResult &) {});
    fixture.Resumed();
    fixture.Answer(700);

    QCOMPARE(fixture.bridge.resumes.size(), 1);
}

void CrunchyrollPluginTests::logTellsWhetherThePluginObserves() {
    Fixture fixture;
    fixture.plugin.SetEnabled(false);
    fixture.plugin.SetEnabled(true);
    fixture.plugin.SetEnabled(true);
    fixture.Resumed();
    QCOMPARE(fixture.log, QStringList({"Crunchyroll recognition disabled",
                                       "Crunchyroll recognition enabled: account=connected poll=30s",
                                       "Crunchyroll login accepted"}));

    Fixture withoutLogin(false);
    withoutLogin.plugin.SetEnabled(true);
    QCOMPARE(withoutLogin.log, QStringList{"Crunchyroll recognition enabled: account=none poll=30s"});
}

void CrunchyrollPluginTests::logShowsWhatEachPollSaw() {
    Fixture fixture;
    fixture.plugin.SetEnabled(true);
    fixture.Resumed();
    fixture.log.clear();
    fixture.Answer(700);
    fixture.Elapse();
    fixture.Answer(700);
    QCOMPARE(fixture.log, QStringList{"Crunchyroll history: items=1 latest=A episode=3 position=700s played=3600s ago"});

    fixture.Elapse();
    fixture.Answer(730);
    QCOMPARE(fixture.log.value(1), QStringLiteral("Crunchyroll history: items=1 latest=A episode=3 position=730s played=3660s ago"));

    fixture.log.clear();
    fixture.Elapse();
    fixture.Fail(CrunchyrollError::Network);
    QCOMPARE(fixture.log, QStringList{"Crunchyroll request failed: network next=60s"});
}

void CrunchyrollPluginTests::logNeverContainsSecrets() {
    Fixture fixture;
    fixture.Observe();
    for (const auto error : {CrunchyrollError::Network, CrunchyrollError::Blocked, CrunchyrollError::Unauthorized}) {
        fixture.Elapse();
        fixture.Fail(error);
    }

    const auto log = fixture.log.join('\n');
    QVERIFY(log.contains("network"));
    for (const auto &secret : {"private", "Ana"}) QVERIFY(!log.contains(secret));
}

void CrunchyrollPluginTests::statusFollowsTheAccount_data() {
    QTest::addColumn<PluginAccountState>("account");
    QTest::addColumn<PluginStatusKind>("kind");
    QTest::addColumn<QString>("message");
    QTest::newRow("none") << PluginAccountState::Disconnected << PluginStatusKind::ActionNeeded
                          << "Connect your account";
    QTest::newRow("login") << PluginAccountState::Connecting << PluginStatusKind::Connecting
                           << "Choose the profile in the Crunchyroll window, then close it.";
    QTest::newRow("connected") << PluginAccountState::Connected << PluginStatusKind::Ready << "Connected as Ana";
    QTest::newRow("refused") << PluginAccountState::NeedsLogin << PluginStatusKind::ActionNeeded << "Sign in again";
    QTest::newRow("failure") << PluginAccountState::Unavailable << PluginStatusKind::Unavailable << "Reason";
}

void CrunchyrollPluginTests::statusFollowsTheAccount() {
    QFETCH(PluginAccountState, account);
    QFETCH(PluginStatusKind, kind);
    QFETCH(QString, message);
    Fixture fixture(account != PluginAccountState::Disconnected && account != PluginAccountState::Connecting);
    if (account == PluginAccountState::Connecting) fixture.account.ConnectAccount();
    if (account == PluginAccountState::NeedsLogin) fixture.account.MarkNeedsLogin();
    if (account == PluginAccountState::Unavailable) fixture.account.MarkUnavailable(QStringLiteral("Reason"));
    QCOMPARE(fixture.account.State(), account);

    QCOMPARE(fixture.plugin.Status(), (PluginStatus{kind, message}));
}

void CrunchyrollPluginTests::accountChangesReachTheStatusCallback() {
    Fixture fixture;
    int changes = 0;
    fixture.plugin.SetStatusChangedCallback([&changes] { ++changes; });

    fixture.account.MarkNeedsLogin();

    QCOMPARE(changes, 1);
}

void CrunchyrollPluginTests::switchingReachesTheStatusCallbackOnce() {
    Fixture fixture(false);
    int changes = 0;
    fixture.plugin.SetStatusChangedCallback([&changes] { ++changes; });

    fixture.plugin.SetEnabled(true);
    fixture.plugin.SetEnabled(true);
    QCOMPARE(changes, 1);
    QVERIFY(fixture.plugin.IsEnabled());
    fixture.plugin.SetEnabled(false);
    QCOMPARE(changes, 2);
}

void CrunchyrollPluginTests::applySettingsChangesTheInterval() {
    Fixture fixture;
    fixture.plugin.ApplySettings({{QStringLiteral("pollSeconds"), 45}});
    fixture.plugin.SetEnabled(true);
    fixture.Resumed();
    fixture.Answer(700);

    QCOMPARE(fixture.Delay(), 45000);
}

QTEST_MAIN(CrunchyrollPluginTests)
#include "CrunchyrollPluginTests.moc"
