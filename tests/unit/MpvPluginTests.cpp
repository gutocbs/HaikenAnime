#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "../../src/application/recognition/PlaybackObservationService.h"
#include "../../src/infrastructure/recognition/QtProcessLauncher.h"
#include "../../src/infrastructure/recognition/mpv/MpvPlugin.h"

namespace {
const QDateTime Start(QDate(2026, 10, 17), QTime(20, 0), QTimeZone::UTC);

class FakeTransport final : public IMpvTransport {
public:
    void open(const QString &pipeName, std::function<void(bool)> completion) override {
        openedPipes.append(pipeName);
        completion(openAttempts++ >= failuresBeforeConnect);
    }
    void write(const QByteArray &bytes) override { written.append(QJsonDocument::fromJson(bytes.trimmed()).object()); }
    void close() override { ++closes; }
    void setReadHandler(std::function<void(const QByteArray &)> handler) override { read = std::move(handler); }
    void setDisconnectedHandler(std::function<void()> handler) override { disconnected = std::move(handler); }

    void event(const QByteArray &json) { read(json + '\n'); }

    int failuresBeforeConnect = 0;
    int openAttempts = 0;
    QStringList openedPipes;
    QList<QJsonObject> written;
    int closes = 0;
    std::function<void(const QByteArray &)> read;
    std::function<void()> disconnected;
};

class FakeLauncher final : public IProcessLauncher {
public:
    bool start(const QString &startedProgram, const QStringList &startedArguments, QString &error) override {
        if (fail) {
            error = QStringLiteral("not found");
            return false;
        }
        program = startedProgram;
        arguments = startedArguments;
        return true;
    }
    [[nodiscard]] bool canStart(const QString &candidate) const override {
        ++checks;
        return candidate == QStringLiteral("mpv");
    }

    bool fail = false;
    mutable int checks = 0;
    QString program;
    QStringList arguments;
};

class FakeScript final : public IMpvWindowScript {
public:
    bool Install(const QString &executable, QString &error) override {
        calls.append(QStringLiteral("install ") + executable);
        if (fail) error = QStringLiteral("denied");
        return !fail;
    }
    bool Remove(const QString &executable, QString &error) override {
        calls.append(QStringLiteral("remove ") + executable);
        if (fail) error = QStringLiteral("denied");
        return !fail;
    }
    bool fail = false;
    QStringList calls;
};

/// An mpv window that plays one file.
class WindowTransport final : public IMpvTransport {
public:
    void open(const QString &, std::function<void(bool)> completion) override { completion(true); }
    void write(const QByteArray &bytes) override {
        const auto message = QJsonDocument::fromJson(bytes).object();
        const auto command = message.value(QStringLiteral("command")).toArray();
        if (command.at(0) != QStringLiteral("get_property")) return;
        const auto data = command.at(1) == QStringLiteral("path") ? QStringLiteral("D:/Anime/05.mkv") : QString();
        read_(QJsonDocument(QJsonObject{{QStringLiteral("request_id"), message.value(QStringLiteral("request_id"))},
                                        {QStringLiteral("error"), QStringLiteral("success")},
                                        {QStringLiteral("data"), data}}).toJson(QJsonDocument::Compact) + '\n');
    }
    void close() override {}
    void setReadHandler(std::function<void(const QByteArray &)> handler) override { read_ = std::move(handler); }
    void setDisconnectedHandler(std::function<void()>) override {}

private:
    std::function<void(const QByteArray &)> read_;
};

class RecordingObserver final : public IPlaybackObserver {
public:
    void onSessionStarted(const PlaybackSession &session, const EpisodeCandidate &candidate) override {
        started.append(session);
        episodes.append(candidate.episode().value_or(0));
    }
    void onSessionUpdated(const PlaybackSessionId &, const PlaybackSnapshot &snapshot) override {
        snapshots.append(snapshot);
    }
    void onSessionStopped(const PlaybackSessionId &, const StopReason reason) override { stops.append(reason); }
    void onSessionDetailsChanged(const PlaybackSessionId &, const EpisodeDetails &value) override {
        details.append(value);
    }

    QList<EpisodeDetails> details;
    QList<PlaybackSession> started;
    QList<int> episodes;
    QList<PlaybackSnapshot> snapshots;
    QList<StopReason> stops;
};

/// Same routing the composition will do: plugin events into the observation policy.
class ObservationAdapter final : public IPlaybackObserver {
public:
    explicit ObservationAdapter(PlaybackObservationService &service) : service_(service) {}
    void onSessionStarted(const PlaybackSession &session, const EpisodeCandidate &candidate) override {
        service_.start(session, candidate);
    }
    void onSessionUpdated(const PlaybackSessionId &id, const PlaybackSnapshot &snapshot) override {
        service_.update(id, snapshot);
    }
    void onSessionStopped(const PlaybackSessionId &id, const StopReason reason) override { service_.stop(id, reason); }

private:
    PlaybackObservationService &service_;
};

EpisodeCandidate candidate(const int episode = 1) {
    return EpisodeCandidate::create(QStringLiteral("One Piece"), 21, 1, episode, 1.0).value();
}
}

class MpvPluginTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void launchPassesIpcServerArgumentBeforeTheFile();
    void launchReturnsSessionIdentifiedByPipe();
    void launchFailureReturnsNoSession();
    void sessionStartsOnlyAfterIpcConnects();
    void sessionWithoutIpcIsNeverReported();
    void launchWithoutKnownEpisodeIsRejected();
    void observesMediaTitleAndDurationAfterConnecting();
    void timeAndPauseChangesBecomeSnapshots();
    void endFileEofStopsSessionAsEnded();
    void shutdownAndDisconnectStopSessionOnce();
    void pathChangeToAnotherFileStopsAsReplaced();
    void launchingAgainReplacesActiveSession();
    void closingBeforeThreeMinutesDoesNotComplete();
    void playingThreeMinutesCompletesOnce();
    void testConnectionChecksExecutable();
    void qtLauncherRejectsMissingProgram();
    void launchedSessionCarriesFileNameAsSourceTitle();
    void mediaTitleAndDurationBecomeDetails();
    void repeatedDetailsAreNotReported();
    void detailsAfterSessionEndAreIgnored();
    void sessionCountsFromTheIpcConnection();
    void slowIpcWithinFifteenSecondsIsStillObserved();
    void logTellsTheDurationOrThatItNeverArrived();
    void enabledPluginReportsWhetherTheExecutableExists();
    void disabledPluginDoesNotLookForTheExecutable();
    void connectionTestRefreshesTheStatus();
    void disablingEndsTheActiveSession();
    void statusCallbackRunsOnlyOnChange();
    void windowsAreLeftAloneByDefault();
    void windowOptionInstallsTheScriptAndObserves();
    void turningTheWindowsOffRemovesTheScript_data();
    void turningTheWindowsOffRemovesTheScript();
    void closingTheAppKeepsTheScript();
    void failedScriptIsExplainedInTheStatus();
    void failedRemovalIsExplainedAndTriedAgain();
    void unknownSettingsKeepTheScript();
    void launchedEpisodeDoesNotEndTheOtherWindows();

private:
    MpvPluginDependencies dependencies();

    FakeTransport *transport = nullptr;
    QList<FakeTransport *> transports;
    /// Dependencies of a plugin that sees one external window playing D:/Anime/05.mkv.
    MpvPluginDependencies WindowDependencies();

    FakeLauncher launcher;
    FakeScript script;
    RecordingObserver observer;
    QDateTime now;
    int pipeCounter = 0;
};

void MpvPluginTests::init() {
    transport = nullptr;
    transports.clear();
    launcher = FakeLauncher();
    script = FakeScript();
    observer = RecordingObserver();
    now = Start;
    pipeCounter = 0;
}

MpvPluginDependencies MpvPluginTests::dependencies() {
    return {.transportFactory = [this] {
                auto created = std::make_unique<FakeTransport>();
                transport = created.get();
                transports.append(created.get());
                return created;
            },
            .launcher = &launcher,
            .schedule = [](int, std::function<void()> callback) { callback(); },
            .clock = [this] { return now; },
            .pipeNameFactory = [this] { return QStringLiteral("haikenanime-mpv-%1").arg(++pipeCounter); }};
}

void MpvPluginTests::launchPassesIpcServerArgumentBeforeTheFile() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;

    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    QCOMPARE(launcher.program, QStringLiteral("mpv"));
    QVERIFY(launcher.arguments.contains(QStringLiteral(R"(--input-ipc-server=\\.\pipe\haikenanime-mpv-1)")));
    QCOMPARE(launcher.arguments.last(), QStringLiteral("D:/Anime/ep01.mkv"));
    QCOMPARE(launcher.arguments.at(launcher.arguments.size() - 2), QStringLiteral("--"));
}

void MpvPluginTests::launchReturnsSessionIdentifiedByPipe() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;

    const auto session = plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error);

    QVERIFY(session.has_value());
    QCOMPARE(session->id.pluginId(), QStringLiteral("mpv"));
    QCOMPARE(session->id.sessionKey(), QStringLiteral("haikenanime-mpv-1"));
    QCOMPARE(session->filePath, QStringLiteral("D:/Anime/ep01.mkv"));
    QCOMPARE(session->userId, QStringLiteral("local"));
    QCOMPARE(session->startedAt, Start);
}

void MpvPluginTests::launchFailureReturnsNoSession() {
    launcher.fail = true;
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;

    QVERIFY(!plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    QVERIFY(!error.isEmpty());
    QVERIFY(observer.started.isEmpty());
}

void MpvPluginTests::sessionStartsOnlyAfterIpcConnects() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;

    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    QCOMPARE(transport->openedPipes, QStringList({QStringLiteral("haikenanime-mpv-1")}));
    QCOMPARE(observer.started.size(), 1);
    QCOMPARE(observer.episodes, QList<int>({1}));
}

void MpvPluginTests::sessionWithoutIpcIsNeverReported() {
    auto deps = dependencies();
    auto factory = deps.transportFactory;
    deps.transportFactory = [factory, this] {
        auto created = factory();
        static_cast<FakeTransport *>(created.get())->failuresBeforeConnect = MpvPlugin::ConnectionAttempts;
        return created;
    };
    QStringList logs;
    deps.log = [&logs](const QString &message) { logs.append(message); };
    MpvPlugin plugin(deps);
    plugin.Observe(observer);
    QString error;

    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    QCOMPARE(transport->openAttempts, MpvPlugin::ConnectionAttempts);
    QVERIFY(observer.started.isEmpty());
    QVERIFY(observer.stops.isEmpty());
    QCOMPARE(logs.size(), 1);
    QVERIFY(logs.first().contains(QStringLiteral("ep01.mkv")));
}

void MpvPluginTests::launchWithoutKnownEpisodeIsRejected() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;

    QVERIFY(!plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {}, error));

    QVERIFY(!error.isEmpty());
    QVERIFY(launcher.program.isEmpty());
}

void MpvPluginTests::observesMediaTitleAndDurationAfterConnecting() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;

    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    QStringList observed;
    for (const auto &command : transport->written) {
        const auto parts = command.value(QStringLiteral("command")).toArray();
        if (parts.at(0).toString() == QStringLiteral("observe_property")) observed.append(parts.at(2).toString());
    }
    QCOMPARE(observed, QStringList({QStringLiteral("pause"), QStringLiteral("time-pos"), QStringLiteral("path"),
                                    QStringLiteral("media-title"), QStringLiteral("duration")}));
}

void MpvPluginTests::timeAndPauseChangesBecomeSnapshots() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    now = Start.addSecs(30);
    transport->event(R"({"event":"property-change","id":2,"name":"time-pos","data":30.4})");
    now = Start.addSecs(31);
    transport->event(R"({"event":"property-change","id":1,"name":"pause","data":true})");

    QCOMPARE(observer.snapshots.size(), 2);
    QCOMPARE(observer.snapshots.at(0).position, std::chrono::seconds(30));
    QCOMPARE(observer.snapshots.at(0).state, PlaybackState::Playing);
    QCOMPARE(observer.snapshots.at(0).observedAt, Start.addSecs(30));
    QCOMPARE(observer.snapshots.at(1).state, PlaybackState::Paused);
    QVERIFY(observer.snapshots.at(1).available);
}

void MpvPluginTests::endFileEofStopsSessionAsEnded() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    transport->event(R"({"event":"end-file","reason":"eof","playlist_entry_id":1})");

    QCOMPARE(observer.stops, QList<StopReason>({StopReason::Ended}));
}

void MpvPluginTests::shutdownAndDisconnectStopSessionOnce() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    transport->event(R"({"event":"end-file","reason":"quit"})");
    transport->event(R"({"event":"shutdown"})");
    transport->disconnected();

    QCOMPARE(observer.stops, QList<StopReason>({StopReason::Closed}));
}

void MpvPluginTests::pathChangeToAnotherFileStopsAsReplaced() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    transport->event(R"({"event":"property-change","id":3,"name":"path","data":"D:/Anime/ep01.mkv"})");
    QVERIFY(observer.stops.isEmpty());
    transport->event(R"({"event":"property-change","id":3,"name":"path","data":"D:/Anime/ep02.mkv"})");

    QCOMPARE(observer.stops, QList<StopReason>({StopReason::Replaced}));
}

void MpvPluginTests::launchingAgainReplacesActiveSession() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate(1)}, error));
    auto *first = transport;

    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep02.mkv"), {.candidate = candidate(2)}, error));

    QCOMPARE(observer.stops, QList<StopReason>({StopReason::Replaced}));
    QCOMPARE(first->closes, 1);
    QCOMPARE(observer.episodes, QList<int>({1, 2}));
    first->event(R"({"event":"shutdown"})");
    QCOMPARE(observer.stops.size(), 1);
}

void MpvPluginTests::closingBeforeThreeMinutesDoesNotComplete() {
    int completed = 0;
    int incomplete = 0;
    PlaybackObservationService service(
        RecognitionPolicy(), {.completed = [&completed](auto &, auto &) { ++completed; },
                              .incomplete = [&incomplete](auto &, auto &, StopReason) { ++incomplete; }});
    ObservationAdapter adapter(service);
    MpvPlugin plugin(dependencies());
    plugin.Observe(adapter);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    QList<int> seconds;
    for (int second = 10; second <= 170; second += 10) seconds.append(second);
    seconds.append(179);
    for (const int second : seconds) {
        now = Start.addSecs(second);
        transport->event(QStringLiteral(R"({"event":"property-change","id":2,"name":"time-pos","data":%1})")
                             .arg(second).toUtf8());
    }
    transport->event(R"({"event":"end-file","reason":"quit"})");

    QCOMPARE(completed, 0);
    QCOMPARE(incomplete, 1);
}

void MpvPluginTests::playingThreeMinutesCompletesOnce() {
    int completed = 0;
    PlaybackObservationService service(RecognitionPolicy(),
                                       {.completed = [&completed](auto &, auto &) { ++completed; }});
    ObservationAdapter adapter(service);
    MpvPlugin plugin(dependencies());
    plugin.Observe(adapter);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    for (int second = 10; second <= 300; second += 10) {
        now = Start.addSecs(second);
        transport->event(QStringLiteral(R"({"event":"property-change","id":2,"name":"time-pos","data":%1})")
                             .arg(second).toUtf8());
    }

    QCOMPARE(completed, 1);
}

void MpvPluginTests::testConnectionChecksExecutable() {
    MpvPlugin plugin(dependencies());
    std::optional<ConnectionTestResult> result;

    plugin.TestConnection([&result](const ConnectionTestResult &value) { result = value; });
    QVERIFY(result.has_value());
    QVERIFY(result->succeeded);

    plugin.setExecutable(QStringLiteral("C:/missing/mpv.exe"));
    plugin.TestConnection([&result](const ConnectionTestResult &value) { result = value; });
    QVERIFY(!result->succeeded);
    QVERIFY(!result->safeMessage.isEmpty());
}

void MpvPluginTests::qtLauncherRejectsMissingProgram() {
    QtProcessLauncher launcher;
    QString error;
    const auto missing = QStringLiteral("C:/haikenanime-missing/mpv.exe");

    QVERIFY(!launcher.canStart(missing));
    QVERIFY(!launcher.start(missing, {QStringLiteral("--version")}, error));
    QVERIFY(error.contains(QStringLiteral("mpv.exe")));
    QVERIFY(!error.contains(QStringLiteral("haikenanime-missing")));
}

void MpvPluginTests::launchedSessionCarriesFileNameAsSourceTitle() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;

    const auto session = plugin.launchEpisode(QStringLiteral("D:/Anime/One Piece 01.mkv"), {.candidate = candidate()}, error);

    QCOMPARE(session->details.sourceTitle, QStringLiteral("One Piece 01.mkv"));
    QCOMPARE(observer.started.first().details.sourceTitle, QStringLiteral("One Piece 01.mkv"));
}

void MpvPluginTests::mediaTitleAndDurationBecomeDetails() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    transport->event(R"({"event":"property-change","id":4,"name":"media-title","data":"One Piece 01"})");
    transport->event(R"({"event":"property-change","id":5,"name":"duration","data":1420.6})");

    QCOMPARE(observer.details.size(), 2);
    QCOMPARE(observer.details.last().title, QStringLiteral("One Piece 01"));
    QCOMPARE(observer.details.last().durationSeconds, std::optional<int>(1420));
    QCOMPARE(observer.details.last().sourceTitle, QStringLiteral("ep01.mkv"));
}

void MpvPluginTests::repeatedDetailsAreNotReported() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    transport->event(R"({"event":"property-change","id":4,"name":"media-title","data":"One Piece 01"})");
    transport->event(R"({"event":"property-change","id":4,"name":"media-title","data":"One Piece 01"})");
    transport->event(R"({"event":"property-change","id":5,"name":"duration","data":null})");

    QCOMPARE(observer.details.size(), 1);
}

void MpvPluginTests::detailsAfterSessionEndAreIgnored() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));
    transport->event(R"({"event":"end-file","reason":"quit"})");

    transport->event(R"({"event":"property-change","id":4,"name":"media-title","data":"Late"})");

    QVERIFY(observer.details.isEmpty());
}

namespace {
/// Each retry waits its delay on the fake clock, like the real timer would.
MpvPluginDependencies withSlowIpc(MpvPluginDependencies deps, QDateTime &now, const int failures) {
    deps.schedule = [&now](const int delayMs, std::function<void()> callback) {
        now = now.addMSecs(delayMs);
        callback();
    };
    auto factory = deps.transportFactory;
    deps.transportFactory = [factory, failures] {
        auto created = factory();
        static_cast<FakeTransport *>(created.get())->failuresBeforeConnect = failures;
        return created;
    };
    return deps;
}
}

void MpvPluginTests::sessionCountsFromTheIpcConnection() {
    MpvPlugin plugin(withSlowIpc(dependencies(), now, 4));
    plugin.Observe(observer);
    QString error;

    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    QCOMPARE(observer.started.size(), 1);
    QCOMPARE(observer.started.first().startedAt, Start.addMSecs(4 * MpvPlugin::ConnectionRetryDelayMs));
}

void MpvPluginTests::slowIpcWithinFifteenSecondsIsStillObserved() {
    MpvPlugin plugin(withSlowIpc(dependencies(), now, 14000 / MpvPlugin::ConnectionRetryDelayMs));
    plugin.Observe(observer);
    QString error;

    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    QCOMPARE(observer.started.size(), 1);
}

void MpvPluginTests::logTellsTheDurationOrThatItNeverArrived() {
    QStringList log;
    auto deps = dependencies();
    deps.info = [&log](const QString &line) { log.append(line); };
    MpvPlugin plugin(deps);
    plugin.Observe(observer);
    QString error;

    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));
    transport->event(R"({"event":"property-change","id":5,"name":"duration","data":1420.6})");
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep02.mkv"), {.candidate = candidate(2)}, error));
    plugin.Stop();

    QCOMPARE(log.size(), 2);
    QVERIFY2(log.first().endsWith(QStringLiteral("duration=1420s")), qPrintable(log.first()));
    QVERIFY2(log.last().endsWith(QStringLiteral("duration=unknown")), qPrintable(log.last()));
}

namespace {
QVariantMap executable(const QString &path) {
    return {{QStringLiteral("executablePath"), path}};
}
}

void MpvPluginTests::enabledPluginReportsWhetherTheExecutableExists() {
    MpvPlugin plugin(dependencies());
    plugin.ApplySettings(executable(QStringLiteral("mpv")));
    plugin.SetEnabled(true);
    QCOMPARE(plugin.Status(), (PluginStatus{PluginStatusKind::Ready, QStringLiteral("Ready")}));

    plugin.ApplySettings(executable(QStringLiteral("C:/missing/mpv.exe")));
    QCOMPARE(plugin.Status(), (PluginStatus{PluginStatusKind::ActionNeeded, QStringLiteral("mpv was not found.")}));
}

void MpvPluginTests::disabledPluginDoesNotLookForTheExecutable() {
    MpvPlugin plugin(dependencies());

    plugin.ApplySettings(executable(QStringLiteral("C:/missing/mpv.exe")));
    plugin.SetEnabled(false);

    QVERIFY(!plugin.IsEnabled());
    QCOMPARE(launcher.checks, 0);
}

void MpvPluginTests::connectionTestRefreshesTheStatus() {
    MpvPlugin plugin(dependencies());
    plugin.SetEnabled(true);
    plugin.setExecutable(QStringLiteral("C:/missing/mpv.exe"));

    plugin.TestConnection([](const ConnectionTestResult &) {});

    QCOMPARE(plugin.Status().kind, PluginStatusKind::ActionNeeded);
}

void MpvPluginTests::disablingEndsTheActiveSession() {
    MpvPlugin plugin(dependencies());
    plugin.Observe(observer);
    plugin.SetEnabled(true);
    QString error;
    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    plugin.SetEnabled(false);
    plugin.SetEnabled(false);

    QCOMPARE(observer.stops, QList<StopReason>{StopReason::Closed});
}

void MpvPluginTests::statusCallbackRunsOnlyOnChange() {
    MpvPlugin plugin(dependencies());
    int changes = 0;
    plugin.SetStatusChangedCallback([&changes] { ++changes; });

    plugin.SetEnabled(true);
    QCOMPARE(changes, 1);
    plugin.SetEnabled(true);
    plugin.ApplySettings(executable(QStringLiteral("mpv")));
    QCOMPARE(changes, 1);

    plugin.ApplySettings(executable(QStringLiteral("C:/missing/mpv.exe")));
    QCOMPARE(changes, 2);
    plugin.SetEnabled(false);
    QCOMPARE(changes, 3);
}

namespace {
QVariantMap Windows(const bool recognize) {
    return {{QStringLiteral("executablePath"), QStringLiteral("mpv")}, {QStringLiteral("recognizeWindows"), recognize}};
}
}

MpvPluginDependencies MpvPluginTests::WindowDependencies() {
    auto deps = dependencies();
    deps.transportFactory = [] { return std::make_unique<WindowTransport>(); };
    deps.schedule = [](int, std::function<void()>) {};
    deps.windowScript = &script;
    deps.listWindowPipes = [] { return QStringList{QStringLiteral("haikenanime-mpv-window-7")}; };
    deps.identify = [](const QString &) { return candidate(5); };
    return deps;
}

void MpvPluginTests::windowsAreLeftAloneByDefault() {
    MpvPlugin plugin(WindowDependencies());
    const auto schema = plugin.SettingsSchema();
    const auto *field = schema.field(QStringLiteral("recognizeWindows"));
    QVERIFY(field != nullptr);
    QCOMPARE(field->defaultValue, QVariant(false));

    plugin.ApplySettings(Windows(false));
    plugin.SetEnabled(true);
    plugin.Observe(observer);
    plugin.SetEnabled(false);

    // Only the script a previous run may have left behind is removed.
    QCOMPARE(script.calls, (QStringList{QStringLiteral("remove mpv"), QStringLiteral("remove mpv")}));
    QVERIFY(observer.started.isEmpty());
}

void MpvPluginTests::windowOptionInstallsTheScriptAndObserves() {
    MpvPlugin plugin(WindowDependencies());

    // Startup applies the settings before the observation begins.
    plugin.ApplySettings(Windows(true));
    plugin.SetEnabled(true);
    QCOMPARE(script.calls, QStringList{QStringLiteral("install mpv")});
    QVERIFY(observer.started.isEmpty());
    plugin.Observe(observer);

    QCOMPARE(observer.episodes, QList<int>{5});
    QCOMPARE(plugin.Status().kind, PluginStatusKind::Ready);
}

void MpvPluginTests::turningTheWindowsOffRemovesTheScript_data() {
    QTest::addColumn<bool>("wholePlugin");
    QTest::newRow("option") << false;
    QTest::newRow("plugin") << true;
}

void MpvPluginTests::turningTheWindowsOffRemovesTheScript() {
    QFETCH(bool, wholePlugin);
    MpvPlugin plugin(WindowDependencies());
    plugin.Observe(observer);
    plugin.ApplySettings(Windows(true));
    plugin.SetEnabled(true);
    QCOMPARE(observer.started.size(), 1);

    plugin.ApplySettings(Windows(wholePlugin));
    plugin.SetEnabled(!wholePlugin);

    QCOMPARE(observer.stops, QList<StopReason>{StopReason::Closed});
    QCOMPARE(script.calls, (QStringList{QStringLiteral("install mpv"), QStringLiteral("remove mpv")}));
}

void MpvPluginTests::closingTheAppKeepsTheScript() {
    {
        MpvPlugin plugin(WindowDependencies());
        plugin.Observe(observer);
        plugin.ApplySettings(Windows(true));
        plugin.SetEnabled(true);

        plugin.Stop();
    }

    QCOMPARE(observer.stops, QList<StopReason>{StopReason::Closed});
    QCOMPARE(script.calls, QStringList{QStringLiteral("install mpv")});
}

void MpvPluginTests::failedScriptIsExplainedInTheStatus() {
    script.fail = true;
    QStringList log;
    auto deps = WindowDependencies();
    deps.log = [&log](const QString &line) { log.append(line); };
    MpvPlugin plugin(deps);
    plugin.ApplySettings(Windows(true));
    plugin.SetEnabled(true);

    QCOMPARE(plugin.Status().kind, PluginStatusKind::ActionNeeded);
    QVERIFY(plugin.Status().safeMessage != QStringLiteral("mpv was not found."));
    QCOMPARE(log.size(), 1);
    ConnectionTestResult result;
    plugin.TestConnection([&result](const ConnectionTestResult &value) { result = value; });
    QVERIFY(!result.succeeded);
    QCOMPARE(result.safeMessage, plugin.Status().safeMessage);

    // Saving again tries again.
    script.fail = false;
    plugin.ApplySettings(Windows(true));
    plugin.SetEnabled(true);
    QCOMPARE(plugin.Status().kind, PluginStatusKind::Ready);
}

void MpvPluginTests::failedRemovalIsExplainedAndTriedAgain() {
    script.fail = true;
    QStringList log;
    auto deps = WindowDependencies();
    deps.log = [&log](const QString &line) { log.append(line); };
    MpvPlugin plugin(deps);
    plugin.ApplySettings(Windows(false));
    plugin.SetEnabled(true);

    QCOMPARE(plugin.Status().kind, PluginStatusKind::ActionNeeded);
    QCOMPARE(plugin.Status().safeMessage,
             QStringLiteral("The script could not be removed from the mpv settings folder."));
    QCOMPARE(log.size(), 1);

    script.fail = false;
    plugin.ApplySettings(Windows(false));
    plugin.SetEnabled(true);
    QCOMPARE(plugin.Status().kind, PluginStatusKind::Ready);
}

void MpvPluginTests::unknownSettingsKeepTheScript() {
    MpvPlugin plugin(WindowDependencies());

    // Settings that cannot be read only turn the plugin off: the option may still be on.
    plugin.SetEnabled(false);

    QVERIFY(script.calls.isEmpty());
}

void MpvPluginTests::launchedEpisodeDoesNotEndTheOtherWindows() {
    MpvPlugin plugin(WindowDependencies());
    plugin.Observe(observer);
    plugin.ApplySettings(Windows(true));
    plugin.SetEnabled(true);
    QString error;

    QVERIFY(plugin.launchEpisode(QStringLiteral("D:/Anime/ep01.mkv"), {.candidate = candidate()}, error));

    QCOMPARE(observer.episodes, (QList<int>{5, 1}));
    QVERIFY(observer.stops.isEmpty());
}

QTEST_MAIN(MpvPluginTests)
#include "MpvPluginTests.moc"
