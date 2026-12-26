#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

#include "../../src/app/MpvAwareLocalFileOpener.h"
#include "../../src/app/RecognitionComposition.h"
#include "../../src/infrastructure/database/SqliteDatabase.h"
#include "CrunchyrollTestSupport.h"
#include "PlexTestSupport.h"

namespace {
class FakeMediaReader final : public IMediaReader {
public:
    bool readAll(QList<Media> &media, QString &error) override {
        error.clear();
        media.clear();
        return true;
    }
};

class FakeChangeWriter final : public IPersonalListChangeWriter {
public:
    bool remove(const Media &, const AniListPendingChange &, QString &) override { return true; }
    bool save(const Media &, const QList<AniListPendingChange> &, QString &) override { return true; }
};

class FakeLauncher final : public IProcessLauncher {
public:
    bool start(const QString &startedProgram, const QStringList &startedArguments, QString &error) override {
        if (fail) {
            error = QStringLiteral("cannot start");
            return false;
        }
        program = startedProgram;
        arguments = startedArguments;
        return true;
    }
    [[nodiscard]] bool canStart(const QString &) const override { return !fail; }

    bool fail = false;
    QString program;
    QStringList arguments;
};

class FakeOpener final : public ILocalFileOpener {
public:
    bool open(const QString &path, QString &error) override {
        error.clear();
        opened.append(path);
        return true;
    }
    QStringList opened;
};

/// Secret store shared across contexts so persistence of the client identifier can be observed.
class SharedSecrets final : public IPluginSecretStore {
public:
    explicit SharedSecrets(FakeSecretStore &store) : store_(store) {}
    bool hasSecret(const QString &p, const QString &k) const override { return store_.hasSecret(p, k); }
    bool readSecret(const QString &p, const QString &k, QString &v, QString &e) override { return store_.readSecret(p, k, v, e); }
    bool writeSecret(const QString &p, const QString &k, const QString &v, QString &e) override {
        return store_.writeSecret(p, k, v, e);
    }
    bool clearSecret(const QString &p, const QString &k, QString &e) override { return store_.clearSecret(p, k, e); }

private:
    FakeSecretStore &store_;
};

/// The context owns its HTTP; the test keeps the routes and requests.
class SharedPlexHttp final : public IPlexHttp {
public:
    explicit SharedPlexHttp(FakePlexHttp &http) : http_(http) {}
    void send(const PlexHttpRequest &request, std::function<void(const PlexHttpResponse &)> completion) override {
        http_.send(request, std::move(completion));
    }

private:
    FakePlexHttp &http_;
};
}

class RecognitionCompositionTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void startsWithoutPlexServerOrMpv();
    void invalidStoredSettingsDoNotBlockStartup();
    void missingDatabaseStillStartsWithWarnings();
    void startupRecoversRecordsInterruptedByACrash();
    void plexClientIdentifierIsPersistent();
    void openerUsesDefaultAppWhileMpvIsDisabled();
    void openerLaunchesConfiguredMpvWithIpcWhenEnabled();
    void openerFallsBackWhenMpvCannotStart();
    void stopAndDestructionShutDownCleanly();
    void crunchyrollIsRegisteredAndEnabledByDefault();
    void defaultBridgeAddsNoWarningWithoutALogin();
    void savedSettingsReachCrunchyroll();
    void savedSessionResumesOnStartup();
    void crunchyrollFailureKeepsMpvAndPlexRunning();
    void destructionWithPendingLoginIsClean();
    void completionPercentsAreConfigurableFromZeroToOneHundred();
    void savedCompletionPercentsChangeThePolicyInUse();
    void savedPlexSettingsAreObservedOnStartup();
    void savingPlexSettingsSelectsTheNewServer();
    void plexWithoutLoginMakesNoRequest();
    void plexPollIntervalComesFromTheSettings();

private:
    RecognitionCompositionDependencies dependencies(QSqlDatabase connection);
    /// Stores a Crunchyroll login and turns the plugin on.
    void EnableCrunchyroll(int pollSeconds = 30);
    /// Stores a Plex login with a server and user "1"; plex.tv lists the servers of the fixture.
    void ConnectPlex(int pollSeconds = 15);

    std::unique_ptr<QTemporaryDir> directory;
    std::unique_ptr<SqliteDatabase> database;
    FakeMediaReader reader;
    FakeChangeWriter changeWriter;
    std::unique_ptr<PersonalListChangeService> changes;
    FakeSecretStore secrets;
    FakePlexHttp plexHttp;
    FakeLauncher *launcher = nullptr;
    FakeCrunchyrollBridge *bridge = nullptr;
    QList<int> delays;
    bool launcherFails = false;
};

void RecognitionCompositionTests::init() {
    directory = std::make_unique<QTemporaryDir>();
    database = std::make_unique<SqliteDatabase>(directory->filePath(QStringLiteral("app.sqlite")));
    QVERIFY(database->open());
    QVERIFY2(database->migrate(), qPrintable(database->lastError()));
    changes = std::make_unique<PersonalListChangeService>(changeWriter);
    secrets = FakeSecretStore();
    plexHttp = FakePlexHttp();
    launcher = nullptr;
    bridge = nullptr;
    delays.clear();
    launcherFails = false;
}

void RecognitionCompositionTests::cleanup() {
    database.reset();
    directory.reset();
}

RecognitionCompositionDependencies RecognitionCompositionTests::dependencies(QSqlDatabase connection) {
    auto fakeLauncher = std::make_unique<FakeLauncher>();
    fakeLauncher->fail = launcherFails;
    launcher = fakeLauncher.get();
    auto fakeBridge = std::make_unique<FakeCrunchyrollBridge>();
    bridge = fakeBridge.get();
    return {.connection = std::move(connection),
            .mediaReader = &reader,
            .changes = changes.get(),
            .secretStore = std::make_unique<SharedSecrets>(secrets),
            .processLauncher = std::move(fakeLauncher),
            .plexHttp = std::make_unique<SharedPlexHttp>(plexHttp),
            .crunchyrollBridge = std::move(fakeBridge),
            .openUrl = [](const QUrl &) { return false; },
            .schedule = [this](const int delay, std::function<void()>) { delays.append(delay); }};
}

void RecognitionCompositionTests::startsWithoutPlexServerOrMpv() {
    const auto context = createRecognitionContext(dependencies(database->connection()));

    QVERIFY(context != nullptr);
    QVERIFY2(context->warnings.isEmpty(), qPrintable(context->warnings.join(QStringLiteral("; "))));
    QVERIFY(context->registry.plugin(QStringLiteral("mpv")) != nullptr);
    QVERIFY(context->registry.plugin(QStringLiteral("plex")) != nullptr);
    QCOMPARE(context->settings->schemas().size(), 4);
    QVERIFY(context->recognition->isRunning());
    QVERIFY(!context->isMpvEnabled());
}

void RecognitionCompositionTests::invalidStoredSettingsDoNotBlockStartup() {
    QSqlQuery query(database->connection());
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO plugin_setting (plugin_id, setting_key, setting_value) VALUES ('plex', 'pollSeconds', 'not json')")));
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO plugin_setting (plugin_id, setting_key, setting_value) VALUES ('mpv', 'enabled', '[\"yes\"]')")));

    const auto context = createRecognitionContext(dependencies(database->connection()));

    QVERIFY(context->recognition->isRunning());
    QVERIFY(!context->warnings.isEmpty());
    QVERIFY(!context->isMpvEnabled());
}

void RecognitionCompositionTests::startupRecoversRecordsInterruptedByACrash() {
    QSqlQuery query(database->connection());
    QVERIFY(query.exec(QStringLiteral(
        "INSERT INTO recognition_record (plugin_id, session_key, user_id, device_id, deduplication_key, title, "
        "media_id, season, episode, confidence, status, diagnostic, sync_state, sync_error, created_at, updated_at) "
        "VALUES ('mpv', 'abc', '', '', 'mpv|abc|21|6', 'One Piece', 21, NULL, 6, 1.0, 'pending', '', "
        "'not-required', '', '2026-10-17T00:00:00Z', '2026-10-17T00:00:00Z')")));

    const auto context = createRecognitionContext(dependencies(database->connection()));

    QVERIFY(query.exec(QStringLiteral("SELECT status, diagnostic FROM recognition_record")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toString(), QStringLiteral("uncertain"));
    QCOMPARE(query.value(1).toString(), QStringLiteral("interrupted"));
}

void RecognitionCompositionTests::missingDatabaseStillStartsWithWarnings() {
    const auto context = createRecognitionContext(dependencies(QSqlDatabase()));

    QVERIFY(context != nullptr);
    QVERIFY(context->recognition->isRunning());
    QVERIFY(!context->warnings.isEmpty());
}

void RecognitionCompositionTests::plexClientIdentifierIsPersistent() {
    QString first;
    {
        const auto context = createRecognitionContext(dependencies(database->connection()));
        QString error;
        QVERIFY(secrets.readSecret(QStringLiteral("plex"), QStringLiteral("clientIdentifier"), first, error));
        QVERIFY(!first.isEmpty());
    }
    const auto context = createRecognitionContext(dependencies(database->connection()));
    QString second;
    QString error;
    QVERIFY(secrets.readSecret(QStringLiteral("plex"), QStringLiteral("clientIdentifier"), second, error));

    QCOMPARE(second, first);
}

void RecognitionCompositionTests::openerUsesDefaultAppWhileMpvIsDisabled() {
    const auto context = createRecognitionContext(dependencies(database->connection()));
    FakeOpener fallback;
    MpvAwareLocalFileOpener opener(fallback, *context);
    QString error;

    QVERIFY(opener.openEpisode({.mediaId = 21, .episode = 3, .path = QStringLiteral("D:/Anime/03.mkv")}, error));

    QCOMPARE(fallback.opened, QStringList({QStringLiteral("D:/Anime/03.mkv")}));
    QVERIFY(launcher->program.isEmpty());
}

void RecognitionCompositionTests::openerLaunchesConfiguredMpvWithIpcWhenEnabled() {
    const auto context = createRecognitionContext(dependencies(database->connection()));
    QString error;
    QVERIFY(context->settings->setValue(QStringLiteral("mpv"), QStringLiteral("enabled"), true, error));
    QVERIFY(context->settings->setValue(QStringLiteral("mpv"), QStringLiteral("executablePath"),
                                        QStringLiteral("C:/Tools/mpv/mpv.exe"), error));
    QVERIFY2(context->settings->save(QStringLiteral("mpv"), error), qPrintable(error));
    applyRecognitionSettings(*context);
    FakeOpener fallback;
    MpvAwareLocalFileOpener opener(fallback, *context);

    QVERIFY2(opener.openEpisode({.mediaId = 21, .episode = 3, .path = QStringLiteral("D:/Anime/03.mkv")}, error),
             qPrintable(error));

    QVERIFY(fallback.opened.isEmpty());
    QCOMPARE(launcher->program, QStringLiteral("C:/Tools/mpv/mpv.exe"));
    QVERIFY(launcher->arguments.first().startsWith(QStringLiteral(R"(--input-ipc-server=\\.\pipe\haikenanime-mpv-)")));
    QCOMPARE(launcher->arguments.last(), QStringLiteral("D:/Anime/03.mkv"));
}

void RecognitionCompositionTests::openerFallsBackWhenMpvCannotStart() {
    launcherFails = true;
    QStringList reported;
    auto withDiagnostics = dependencies(database->connection());
    withDiagnostics.diagnostics = [&reported](const QString &message) { reported.append(message); };
    const auto context = createRecognitionContext(std::move(withDiagnostics));
    QString error;
    QVERIFY(context->settings->setValue(QStringLiteral("mpv"), QStringLiteral("enabled"), true, error));
    QVERIFY(context->settings->save(QStringLiteral("mpv"), error));
    applyRecognitionSettings(*context);
    FakeOpener fallback;
    MpvAwareLocalFileOpener opener(fallback, *context);

    QVERIFY(opener.openEpisode({.mediaId = 21, .episode = 3, .path = QStringLiteral("D:/Anime/03.mkv")}, error));

    QCOMPARE(fallback.opened, QStringList({QStringLiteral("D:/Anime/03.mkv")}));
    // Raised long after startup: it must reach the log, not just a list nobody reads anymore.
    QVERIFY2(reported.join(QLatin1Char(';')).contains(QStringLiteral("mpv could not be started")),
             qPrintable(reported.join(QLatin1Char(';'))));
}

void RecognitionCompositionTests::stopAndDestructionShutDownCleanly() {
    auto context = createRecognitionContext(dependencies(database->connection()));
    context->recognition->stop();
    QVERIFY(!context->recognition->isRunning());
    context->recognition->start();

    context.reset();

    QVERIFY(context == nullptr);
}

void RecognitionCompositionTests::EnableCrunchyroll(const int pollSeconds) {
    QString error;
    QVERIFY(secrets.writeSecret(
        QStringLiteral("crunchyroll"), QStringLiteral("session"),
        QStringLiteral(R"({"token":"t","deviceId":"d","profileId":"p","profileName":"Ana"})"), error));
    QSqlQuery query(database->connection());
    QVERIFY(query.exec(QStringLiteral("INSERT INTO plugin_setting (plugin_id, setting_key, setting_value) "
                                      "VALUES ('crunchyroll', 'enabled', '[true]'), ('crunchyroll', 'pollSeconds', '[%1]')")
                           .arg(pollSeconds)));
}

void RecognitionCompositionTests::crunchyrollIsRegisteredAndEnabledByDefault() {
    const auto context = createRecognitionContext(dependencies(database->connection()));

    QVERIFY(context->registry.plugin(QStringLiteral("crunchyroll")) != nullptr);
    QCOMPARE(context->settings->values(QStringLiteral("crunchyroll")).value(QStringLiteral("enabled")), QVariant(true));
    QVERIFY(bridge->requests.isEmpty());
}

void RecognitionCompositionTests::defaultBridgeAddsNoWarningWithoutALogin() {
    auto withDefaultBridge = dependencies(database->connection());
    withDefaultBridge.crunchyrollBridge.reset();
    const auto context = createRecognitionContext(std::move(withDefaultBridge));

    QVERIFY2(context->warnings.isEmpty(), qPrintable(context->warnings.join(QStringLiteral("; "))));
    QVERIFY(context->recognition->isRunning());
}

void RecognitionCompositionTests::savedSettingsReachCrunchyroll() {
    EnableCrunchyroll(45);
    const auto context = createRecognitionContext(dependencies(database->connection()));
    bridge->AnswerResume(CrunchyrollError::None, LoginFor(QStringLiteral("t"), QStringLiteral("p")));
    bridge->AnswerHistory(CrunchyrollError::None);
    QVERIFY(delays.contains(45000));

    QString error;
    QVERIFY(context->settings->setValue(QStringLiteral("crunchyroll"), QStringLiteral("enabled"), false, error));
    QVERIFY(context->settings->save(QStringLiteral("crunchyroll"), error));
    applyRecognitionSettings(*context);
    QCOMPARE(bridge->requests.last(), QStringLiteral("shutdown"));
}

void RecognitionCompositionTests::savedSessionResumesOnStartup() {
    EnableCrunchyroll();
    const auto context = createRecognitionContext(dependencies(database->connection()));

    QCOMPARE(bridge->requests, QStringList{QStringLiteral("resume")});
    QCOMPARE(bridge->resumedSession.token, QStringLiteral("t"));
    QCOMPARE(context->crunchyrollAccount->displayName(), QStringLiteral("Ana"));
}

void RecognitionCompositionTests::crunchyrollFailureKeepsMpvAndPlexRunning() {
    EnableCrunchyroll();
    const auto context = createRecognitionContext(dependencies(database->connection()));
    bridge->AnswerResume(CrunchyrollError::BridgeMissing);

    QCOMPARE(context->crunchyrollAccount->state(), PluginAccountState::Unavailable);
    QVERIFY(context->recognition->isRunning());
    QVERIFY(context->plex->isPolling());
    QVERIFY(context->registry.plugin(QStringLiteral("mpv")) != nullptr);
}

void RecognitionCompositionTests::destructionWithPendingLoginIsClean() {
    auto context = createRecognitionContext(dependencies(database->connection()));
    context->crunchyrollAccount->connectAccount();
    QCOMPARE(bridge->requests, QStringList{QStringLiteral("login")});

    context.reset();

    QVERIFY(context == nullptr);
}

void RecognitionCompositionTests::completionPercentsAreConfigurableFromZeroToOneHundred() {
    const auto context = createRecognitionContext(dependencies(database->connection()));
    const auto schemas = context->settings->schemas();
    const auto recognition = std::find_if(schemas.cbegin(), schemas.cend(), [](const PluginSettingsSchema &schema) {
        return schema.pluginId == QStringLiteral("recognition");
    });
    QVERIFY(recognition != schemas.cend());
    const auto fields = recognition->fields;
    const auto fieldOf = [&fields](const QString &key) {
        return *std::find_if(fields.cbegin(), fields.cend(), [&key](const auto &field) { return field.key == key; });
    };
    const QHash<QString, int> defaults{{QStringLiteral("singleEpisodeCompletionPercent"), 80},
                                       {QStringLiteral("episodeCompletionPercent"), 0}};

    QCOMPARE(fields.size(), 3);
    for (auto entry = defaults.cbegin(); entry != defaults.cend(); ++entry) {
        const auto field = fieldOf(entry.key());
        QCOMPARE(field.defaultValue.toInt(), entry.value());
        QCOMPARE(field.minimum, std::optional<double>(0));
        QCOMPARE(field.maximum, std::optional<double>(100));
    }
}

void RecognitionCompositionTests::savedCompletionPercentsChangeThePolicyInUse() {
    const auto context = createRecognitionContext(dependencies(database->connection()));
    QString error;
    QVERIFY(context->settings->setValue(QStringLiteral("recognition"), QStringLiteral("singleEpisodeCompletionPercent"),
                                        100, error));
    QVERIFY(context->settings->setValue(QStringLiteral("recognition"), QStringLiteral("episodeCompletionPercent"), 70,
                                        error));
    QVERIFY2(context->settings->save(QStringLiteral("recognition"), error), qPrintable(error));

    applyRecognitionSettings(*context);

    QCOMPARE(context->recognition->policy().completionPercents().singleEpisode, 100);
    QCOMPARE(context->recognition->policy().completionPercents().episode, 70);
}

void RecognitionCompositionTests::ConnectPlex(const int pollSeconds) {
    QString error;
    QVERIFY(secrets.writeSecret(QStringLiteral("plex"), QStringLiteral("token"), QStringLiteral("account-token"), error));
    QSqlQuery query(database->connection());
    QVERIFY(query.exec(QStringLiteral("INSERT INTO plugin_setting (plugin_id, setting_key, setting_value) VALUES "
                                      "('plex', 'serverId', '[\"server-abc\"]'), ('plex', 'selectedUsers', '[\"1\"]'), "
                                      "('plex', 'pollSeconds', '[%1]')")
                           .arg(pollSeconds)));
    plexHttp.route(QStringLiteral("GET https://clients.plex.tv/api/v2/resources"),
                   {.status = 200, .body = PlexFixture(QStringLiteral("plex-resources.json"))});
}

void RecognitionCompositionTests::savedPlexSettingsAreObservedOnStartup() {
    ConnectPlex();
    const auto context = createRecognitionContext(dependencies(database->connection()));

    QVERIFY(context->plex->server().has_value());
    QCOMPARE(context->plex->server()->clientIdentifier, QStringLiteral("server-abc"));
    QCOMPARE(plexHttp.requests.first().url.host(), QStringLiteral("clients.plex.tv"));
    QVERIFY(plexHttp.requests.last().url.path().endsWith(QStringLiteral("/status/sessions")));
}

void RecognitionCompositionTests::savingPlexSettingsSelectsTheNewServer() {
    ConnectPlex();
    const auto context = createRecognitionContext(dependencies(database->connection()));
    QString error;
    QVERIFY(context->settings->setValue(QStringLiteral("plex"), QStringLiteral("serverId"),
                                        QStringLiteral("server-friend"), error));
    QVERIFY(context->settings->save(QStringLiteral("plex"), error));

    applyRecognitionSettings(*context);

    QCOMPARE(context->plex->server()->clientIdentifier, QStringLiteral("server-friend"));
}

void RecognitionCompositionTests::plexWithoutLoginMakesNoRequest() {
    const auto context = createRecognitionContext(dependencies(database->connection()));

    QVERIFY(plexHttp.requests.isEmpty());
    QVERIFY(context->plex->isPolling());
}

void RecognitionCompositionTests::plexPollIntervalComesFromTheSettings() {
    ConnectPlex(20);
    const auto context = createRecognitionContext(dependencies(database->connection()));

    QVERIFY(delays.contains(20000));
}

QTEST_MAIN(RecognitionCompositionTests)
#include "RecognitionCompositionTests.moc"
