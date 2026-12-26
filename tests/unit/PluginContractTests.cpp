#include <QtTest>

#include <memory>

#include "../../src/infrastructure/recognition/crunchyroll/CrunchyrollPlugin.h"
#include "../../src/infrastructure/recognition/mpv/MpvPlugin.h"
#include "../../src/infrastructure/recognition/plex/PlexPlugin.h"
#include "CrunchyrollTestSupport.h"
#include "PlexTestSupport.h"

namespace {
class CountingObserver final : public IPlaybackObserver {
public:
    void onSessionStarted(const PlaybackSession &, const EpisodeCandidate &) override { ++started; }
    void onSessionUpdated(const PlaybackSessionId &, const PlaybackSnapshot &) override { ++updated; }
    void onSessionStopped(const PlaybackSessionId &, StopReason) override { ++stopped; }

    int started = 0;
    int updated = 0;
    int stopped = 0;
};

/// A plugin with everything it needs to observe a playback.
class Subject {
public:
    virtual ~Subject() = default;
    virtual IPlaybackPlugin &Plugin() = 0;
    /// Enables the plugin and leaves one session active.
    virtual void Play(IPlaybackObserver &observer) = 0;
    /// The player or service keeps reporting the playback, and everything pending happens.
    virtual void KeepPlaying() = 0;
};

class MpvSubject final : public Subject {
public:
    IPlaybackPlugin &Plugin() override { return plugin_; }
    void Play(IPlaybackObserver &observer) override {
        plugin_.Observe(observer);
        plugin_.SetEnabled(true);
        QString error;
        QVERIFY(plugin_.launchEpisode(QStringLiteral("D:/Anime/01.mkv"),
                                      {.candidate = EpisodeCandidate::create(QStringLiteral("One Piece"), 21, 1, 1, 1.0)},
                                      error));
    }
    void KeepPlaying() override {
        if (transport_ && transport_->read) {
            transport_->read(R"({"event":"property-change","id":2,"name":"time-pos","data":120.0})" "\n");
        }
    }

private:
    struct Transport final : IMpvTransport {
        void open(const QString &, std::function<void(bool)> completion) override { completion(true); }
        void write(const QByteArray &) override {}
        void close() override {}
        void setReadHandler(std::function<void(const QByteArray &)> handler) override { read = std::move(handler); }
        void setDisconnectedHandler(std::function<void()>) override {}
        std::function<void(const QByteArray &)> read;
    };
    struct Launcher final : IProcessLauncher {
        bool start(const QString &, const QStringList &, QString &) override { return true; }
        [[nodiscard]] bool canStart(const QString &) const override { return true; }
    };

    Transport *transport_ = nullptr;
    Launcher launcher_;
    MpvPlugin plugin_{{.transportFactory = [this] {
                           auto transport = std::make_unique<Transport>();
                           transport_ = transport.get();
                           return transport;
                       },
                       .launcher = &launcher_}};
};

class PlexSubject final : public Subject {
public:
    PlexSubject() {
        QString error;
        secrets_.writeSecret(QStringLiteral("plex"), QStringLiteral("token"), QStringLiteral("account-token"), error);
        http_.route(QStringLiteral("GET https://clients.plex.tv/api/v2/resources"),
                    {.status = 200, .body = PlexFixture(QStringLiteral("plex-resources.json"))});
        http_.route(QStringLiteral("GET https://10-0-0-20.server-abc.plex.direct:32400/status/sessions"),
                    {.status = 200, .body = R"({"MediaContainer":{"size":1,"Metadata":[{"type":"episode","sessionKey":"7",
                        "grandparentTitle":"One Piece","title":"Episode","parentIndex":1,"index":1,"viewOffset":60000,
                        "User":{"id":"1","title":"Ana"},"Player":{"machineIdentifier":"tv","state":"playing"}}]}})"});
        authentication_ = std::make_unique<PlexAuthentication>(PlexAuthenticationDependencies{
            .http = &http_, .secrets = &secrets_, .identity = identity_, .openUrl = [](const QUrl &) { return true; }});
        plugin_ = std::make_unique<PlexPlugin>(PlexPluginDependencies{
            .api = &api_, .authentication = authentication_.get(),
            .schedule = [this](int, std::function<void()> work) { scheduled_.append(std::move(work)); }});
    }
    IPlaybackPlugin &Plugin() override { return *plugin_; }
    void Play(IPlaybackObserver &observer) override {
        plugin_->ApplySettings({{QStringLiteral("serverId"), QStringLiteral("server-abc")},
                                {QStringLiteral("selectedUsers"), QStringLiteral("1")}});
        plugin_->Observe(observer);
        plugin_->SetEnabled(true);
        // Whatever comes next waits for KeepPlaying.
        http_.hold = true;
        plugin_->pollSessions();
    }
    void KeepPlaying() override {
        while (!http_.held.isEmpty()) http_.Release();
        for (const auto &work : std::exchange(scheduled_, {})) work();
        while (!http_.held.isEmpty()) http_.Release();
    }

private:
    PlexClientIdentity identity_{.clientIdentifier = QStringLiteral("client-123")};
    FakePlexHttp http_;
    FakeSecretStore secrets_;
    PlexApiClient api_{http_, identity_};
    QList<std::function<void()>> scheduled_;
    std::unique_ptr<PlexAuthentication> authentication_;
    std::unique_ptr<PlexPlugin> plugin_;
};

class CrunchyrollSubject final : public Subject {
public:
    IPlaybackPlugin &Plugin() override { return plugin_; }
    void Play(IPlaybackObserver &observer) override {
        account_.ConnectAccount();
        bridge_.AnswerLogin(CrunchyrollError::None, LoginFor());
        plugin_.Observe(observer);
        plugin_.SetEnabled(true);
        if (!bridge_.resumes.isEmpty()) bridge_.AnswerResume(CrunchyrollError::None, LoginFor());
        for (const int playhead : {700, 730}) {
            Answer(playhead);
            Elapse();
        }
    }
    void KeepPlaying() override {
        while (!bridge_.histories.isEmpty()) Answer(760);
        if (!scheduled_.isEmpty()) Elapse();
    }

private:
    void Answer(const int playhead) {
        bridge_.AnswerHistory(CrunchyrollError::None, {.items = {{.contentId = QStringLiteral("A"),
                                                                  .kind = CrunchyrollKind::Episode,
                                                                  .seriesTitle = QStringLiteral("Frieren"),
                                                                  .title = QStringLiteral("Episode"),
                                                                  .episodeNumber = 3,
                                                                  .playheadSeconds = playhead,
                                                                  .datePlayed = now_.addSecs(-3600)}},
                                                       .session = std::nullopt});
    }
    void Elapse() {
        const auto work = scheduled_.takeLast();
        now_ = now_.addMSecs(work.first);
        work.second();
    }

    FakeCrunchyrollBridge bridge_;
    MemorySecretStore secrets_;
    CrunchyrollAccount account_{bridge_, secrets_};
    QDateTime now_{QDate(2026, 12, 25), QTime(20, 0), QTimeZone::UTC};
    QList<QPair<int, std::function<void()>>> scheduled_;
    CrunchyrollPlugin plugin_{{.bridge = &bridge_,
                               .account = &account_,
                               .schedule = [this](const int delay, std::function<void()> work) {
                                   scheduled_.append({delay, std::move(work)});
                               },
                               .clock = [this] { return now_; }}};
};

std::unique_ptr<Subject> Create(const QString &id) {
    if (id == QStringLiteral("mpv")) return std::make_unique<MpvSubject>();
    if (id == QStringLiteral("plex")) return std::make_unique<PlexSubject>();
    return std::make_unique<CrunchyrollSubject>();
}

void EveryPlugin() {
    QTest::addColumn<QString>("id");
    for (const auto *id : {"mpv", "plex", "crunchyroll"}) QTest::newRow(id) << QString::fromLatin1(id);
}
}

/// What the application expects from every plugin. A new one only needs a Subject.
class PluginContractTests final : public QObject {
    Q_OBJECT

private slots:
    void hasIdentityAndSwitch_data() { EveryPlugin(); }
    void hasIdentityAndSwitch();
    void disablingEndsTheSessionForGood_data() { EveryPlugin(); }
    void disablingEndsTheSessionForGood();
    void stoppingTwiceIsSafe_data() { EveryPlugin(); }
    void stoppingTwiceIsSafe();
    void switchingIsReported_data() { EveryPlugin(); }
    void switchingIsReported();
    void connectionTestAlwaysAnswers_data() { EveryPlugin(); }
    void connectionTestAlwaysAnswers();
};

void PluginContractTests::hasIdentityAndSwitch() {
    QFETCH(QString, id);
    const auto subject = Create(id);
    auto &plugin = subject->Plugin();
    const auto schema = plugin.SettingsSchema();

    QCOMPARE(plugin.Id(), id);
    QVERIFY(!plugin.DisplayName().isEmpty());
    QCOMPARE(schema.pluginId, id);
    const auto field = schema.field(PluginEnabledKey);
    QVERIFY(field);
    QCOMPARE(field->type, PluginSettingType::Boolean);
    QCOMPARE(field->defaultValue.typeId(), QMetaType::Bool);
}

void PluginContractTests::disablingEndsTheSessionForGood() {
    QFETCH(QString, id);
    const auto subject = Create(id);
    CountingObserver observer;
    subject->Play(observer);
    QCOMPARE(observer.started, 1);
    QCOMPARE(observer.stopped, 0);

    subject->Plugin().SetEnabled(false);
    const int updates = observer.updated;
    subject->KeepPlaying();
    subject->KeepPlaying();

    QVERIFY(!subject->Plugin().IsEnabled());
    QCOMPARE(observer.stopped, 1);
    QCOMPARE(observer.started, 1);
    QCOMPARE(observer.updated, updates);
}

void PluginContractTests::stoppingTwiceIsSafe() {
    QFETCH(QString, id);
    const auto subject = Create(id);
    CountingObserver observer;
    subject->Play(observer);

    subject->Plugin().Stop();
    subject->Plugin().Stop();
    subject->KeepPlaying();

    QCOMPARE(observer.stopped, 1);
    QCOMPARE(observer.started, 1);
}

void PluginContractTests::switchingIsReported() {
    QFETCH(QString, id);
    const auto subject = Create(id);
    auto &plugin = subject->Plugin();
    plugin.SetEnabled(false);
    int changes = 0;
    plugin.SetStatusChangedCallback([&changes] { ++changes; });

    plugin.SetEnabled(true);
    QVERIFY(changes > 0);
    changes = 0;
    plugin.SetEnabled(false);
    QVERIFY(changes > 0);
}

void PluginContractTests::connectionTestAlwaysAnswers() {
    QFETCH(QString, id);
    const auto subject = Create(id);
    QStringList answers;
    const auto record = [&answers](const ConnectionTestResult &result) { answers.append(result.safeMessage); };

    // Before any login or playback, and interrupted while a request may be pending.
    subject->Plugin().TestConnection(record);
    subject->KeepPlaying();
    QCOMPARE(answers.size(), 1);
    CountingObserver observer;
    subject->Play(observer);
    subject->Plugin().TestConnection(record);
    subject->Plugin().Stop();
    subject->KeepPlaying();

    QCOMPARE(answers.size(), 2);
    QVERIFY(!answers.contains(QString()));
}

QTEST_MAIN(PluginContractTests)
#include "PluginContractTests.moc"
