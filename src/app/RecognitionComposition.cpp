#include "RecognitionComposition.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QTimer>
#include <QUuid>

#include "../infrastructure/database/SqliteLocalEpisodeReader.h"
#include "../infrastructure/library/AnitomyLocalFileRecognizer.h"
#include "../infrastructure/recognition/QtProcessLauncher.h"
#include "../infrastructure/recognition/crunchyroll/CrunchyrollBridgeClient.h"
#include "../infrastructure/recognition/mpv/MpvWindowPipes.h"
#include "../infrastructure/recognition/mpv/MpvWindowScriptFile.h"
#include "../infrastructure/recognition/mpv/QtLocalSocketMpvTransport.h"
#include "../infrastructure/secrets/WindowsPluginSecretStore.h"

#include <utility>

namespace {
const auto SingleEpisodePercentKey = QStringLiteral("singleEpisodeCompletionPercent");
const auto EpisodePercentKey = QStringLiteral("episodeCompletionPercent");
const auto ClientIdentifierKey = QStringLiteral("clientIdentifier");
constexpr int PlexHttpTimeoutMs = 15000;

PluginSettingsSchema RecognitionSchema() {
    return {.pluginId = RecognitionSettingsId,
            .displayName = QCoreApplication::translate("RecognitionComposition", "Automatic recognition"),
            .fields = {{.key = QStringLiteral("minimumPlaybackSeconds"),
                        .type = PluginSettingType::Number,
                        .label = QCoreApplication::translate("RecognitionComposition", "Minimum playback (seconds)"),
                        .description = QCoreApplication::translate(
                            "RecognitionComposition",
                            "Continuous playback needed before an unseen episode is marked watched."),
                        .defaultValue = RecognitionPolicy::DefaultMinimumPlaybackSeconds,
                        .minimum = 30,
                        .maximum = 3600},
                       {.key = SingleEpisodePercentKey,
                        .type = PluginSettingType::Number,
                        .label = QCoreApplication::translate("RecognitionComposition", "Movies and single-episode titles (%)"),
                        .description = QCoreApplication::translate(
                            "RecognitionComposition",
                            "How far into the video you must be. 0 uses only the minimum playback; "
                            "100 means the end. Without a known duration, progress does not change."),
                        .defaultValue = CompletionPercents().singleEpisode,
                        .minimum = 0,
                        .maximum = 100},
                       {.key = EpisodePercentKey,
                        .type = PluginSettingType::Number,
                        .label = QCoreApplication::translate("RecognitionComposition", "Series episodes (%)"),
                        .description = QCoreApplication::translate(
                            "RecognitionComposition",
                            "How far into the video you must be. 0 uses only the minimum playback; "
                            "100 means the end. Without a known duration, progress does not change."),
                        .defaultValue = CompletionPercents().episode,
                        .minimum = 0,
                        .maximum = 100}}};
}

/// Persistent per installation; kept in the secret store so it never appears in the settings UI.
QString PlexClientIdentifier(IPluginSecretStore &secrets, RecognitionContext &context) {
    QString identifier;
    QString error;
    if (secrets.readSecret(PlexAuthentication::PluginId, ClientIdentifierKey, identifier, error) && !identifier.isEmpty()) {
        return identifier;
    }
    identifier = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!secrets.writeSecret(PlexAuthentication::PluginId, ClientIdentifierKey, identifier, error)) {
        context.Warn(QStringLiteral("The Plex client identifier could not be stored; a temporary one is used."));
    }
    return identifier;
}

void RegisterSchema(RecognitionContext &context, const PluginSettingsSchema &schema) {
    QString error;
    if (!context.settings->registerSchema(schema, error)) {
        // Unreadable settings must not block startup; the plugin stays off until they can be read.
        context.Warn(QStringLiteral("Settings of '%1' could not be loaded: %2").arg(schema.pluginId, error));
    }
}

using Schedule = std::function<void(int delayMs, std::function<void()>)>;

std::unique_ptr<MpvPlugin> CreateMpv(RecognitionContext &context, RecognitionCompositionDependencies &dependencies,
                                     const Schedule &schedule) {
    context.processLauncher = dependencies.processLauncher ? std::move(dependencies.processLauncher)
                                                           : std::make_unique<QtProcessLauncher>();
    context.mpvWindowScript = dependencies.mpvWindowScript
        ? std::move(dependencies.mpvWindowScript)
        : std::make_unique<MpvWindowScriptFile>(MpvConfigurationFolders::FromEnvironment());
    context.localEpisodes = std::make_unique<SqliteLocalEpisodeReader>(dependencies.connection);
    context.fileNames = std::make_unique<AnitomyLocalFileRecognizer>();
    context.localPaths = std::make_unique<LocalPathEpisodeIdentifier>(*context.localEpisodes, *context.fileNames,
                                                                      dependencies.diagnostics);
    return std::make_unique<MpvPlugin>(MpvPluginDependencies{
        .transportFactory = [] { return std::make_unique<QtLocalSocketMpvTransport>(); },
        .launcher = context.processLauncher.get(),
        .schedule = schedule,
        .log = dependencies.diagnostics,
        .info = dependencies.info,
        .windowScript = context.mpvWindowScript.get(),
        .listWindowPipes = ListMpvWindowPipes,
        .identify = [paths = context.localPaths.get()](const QString &path) { return paths->Identify(path); }});
}

std::unique_ptr<PlexPlugin> CreatePlex(RecognitionContext &context, RecognitionCompositionDependencies &dependencies,
                                       const Schedule &schedule, const std::function<bool(const QUrl &)> &openUrl) {
    context.network = std::make_unique<QNetworkAccessManager>();
    context.plexHttp = dependencies.plexHttp ? std::move(dependencies.plexHttp)
                                             : std::make_unique<QtPlexHttp>(*context.network, PlexHttpTimeoutMs);
    const PlexClientIdentity identity{.clientIdentifier = PlexClientIdentifier(*context.secrets, context)};
    context.plexApi = std::make_unique<PlexApiClient>(*context.plexHttp, identity);
    context.plexAuthentication = std::make_unique<PlexAuthentication>(PlexAuthenticationDependencies{
        .http = context.plexHttp.get(), .secrets = context.secrets.get(), .identity = identity,
        .openUrl = openUrl, .schedule = schedule});
    return std::make_unique<PlexPlugin>(PlexPluginDependencies{
        .api = context.plexApi.get(), .authentication = context.plexAuthentication.get(), .schedule = schedule,
        .log = dependencies.info,
        .warning = [&context](const QString &message) { context.Warn(message); }});
}

std::unique_ptr<CrunchyrollPlugin> CreateCrunchyroll(RecognitionContext &context,
                                                     RecognitionCompositionDependencies &dependencies,
                                                     const Schedule &schedule) {
    context.crunchyrollBridge = std::move(dependencies.crunchyrollBridge);
    if (!context.crunchyrollBridge) {
        context.crunchyrollBridge = std::make_unique<CrunchyrollBridgeClient>(
            CrunchyrollBridgeOptions{.executable = QCoreApplication::applicationDirPath()
                                                   + QStringLiteral("/crunchyroll-bridge.exe")},
            dependencies.info);
    }
    context.crunchyrollAccount = std::make_unique<CrunchyrollAccount>(*context.crunchyrollBridge, *context.secrets,
                                                                       dependencies.diagnostics);
    return std::make_unique<CrunchyrollPlugin>(CrunchyrollPluginDependencies{
        .bridge = context.crunchyrollBridge.get(), .account = context.crunchyrollAccount.get(), .schedule = schedule,
        .log = dependencies.info});
}

/// The single step that makes a plugin part of the application: settings, screens and recognition.
template <typename Plugin>
Plugin *RegisterPlugin(RecognitionContext &context, std::unique_ptr<Plugin> plugin) {
    auto *registered = plugin.get();
    RegisterSchema(context, plugin->SettingsSchema());
    return context.registry.registerPlugin(std::move(plugin)) ? registered : nullptr;
}
}

std::unique_ptr<RecognitionContext> createRecognitionContext(RecognitionCompositionDependencies dependencies) {
    auto context = std::make_unique<RecognitionContext>();
    auto &ctx = *context;
    ctx.warningSink = dependencies.diagnostics;
    if (dependencies.mediaReader == nullptr || dependencies.changes == nullptr) {
        ctx.Warn(QStringLiteral("The local library is unavailable; automatic recognition is disabled."));
        return context;
    }
    if (!dependencies.connection.isValid() || !dependencies.connection.isOpen()) {
        ctx.Warn(QStringLiteral("The local database is unavailable; recognitions will not be saved."));
    }

    ctx.timerOwner = std::make_unique<QObject>();
    auto schedule = dependencies.schedule;
    if (!schedule) {
        schedule = [owner = ctx.timerOwner.get()](const int delayMs, std::function<void()> callback) {
            QTimer::singleShot(delayMs, owner, std::move(callback));
        };
    }
    auto openUrl = dependencies.openUrl;
    if (!openUrl) openUrl = [](const QUrl &url) { return QDesktopServices::openUrl(url); };

    ctx.secrets = dependencies.secretStore ? std::move(dependencies.secretStore)
                                           : std::make_unique<WindowsPluginSecretStore>();
    ctx.settingsRepository = std::make_unique<SqlitePluginSettingsRepository>(dependencies.connection);
    ctx.settings = std::make_unique<PluginSettingsService>(*ctx.settingsRepository, *ctx.secrets);
    ctx.historyRepository = std::make_unique<SqliteRecognitionHistoryRepository>(dependencies.connection);
    ctx.progressWriter = std::make_unique<PersonalListProgressWriter>(*dependencies.changes, dependencies.progressApplied);
    ctx.history = std::make_unique<RecognitionHistoryService>(*ctx.historyRepository, *ctx.progressWriter);
    // Before any plugin runs: records a crash left half-written must not stay "pending" forever.
    if (QString recoveryError; dependencies.connection.isOpen() && !ctx.history->recoverInterrupted(recoveryError)) {
        ctx.Warn(QStringLiteral("Interrupted recognitions could not be recovered: %1").arg(recoveryError));
    }
    // The decision reads the one media fresh from SQLite; only title matching uses a cached catalog.
    ctx.progressReader = std::make_unique<SqliteMediaProgressReader>(dependencies.connection);
    ctx.decisions = std::make_unique<ProgressDecisionService>(*ctx.progressReader, RecognitionPolicy());
    ctx.resolver = std::make_unique<CatalogEpisodeCandidateResolver>(*dependencies.mediaReader, dependencies.info,
                                                                     dependencies.diagnostics);

    RegisterSchema(ctx, RecognitionSchema());
    ctx.registry.SetStatusLog(dependencies.info);
    ctx.mpv = RegisterPlugin(ctx, CreateMpv(ctx, dependencies, schedule));
    RegisterPlugin(ctx, CreatePlex(ctx, dependencies, schedule, openUrl));
    RegisterPlugin(ctx, CreateCrunchyroll(ctx, dependencies, schedule));

    ctx.recognition = std::make_unique<EpisodeRecognitionService>(ctx.registry, *ctx.resolver, *ctx.decisions,
                                                                  *ctx.history, RecognitionPolicy(),
                                                                  dependencies.diagnostics);
    applyRecognitionSettings(ctx);
    ctx.recognition->start();
    return context;
}

void ApplyPluginSettings(RecognitionContext &context, const QString &pluginId) {
    auto *plugin = context.registry.plugin(pluginId);
    if (!context.settings || plugin == nullptr) return;
    if (!context.settings->IsReadable(pluginId)) {
        plugin->SetEnabled(false);
        return;
    }
    const auto values = context.settings->SavedValues(pluginId);
    plugin->ApplySettings(values);
    plugin->SetEnabled(values.value(PluginEnabledKey).toBool());
}

void ApplyRecognitionRules(RecognitionContext &context) {
    if (!context.settings || !context.recognition) return;
    const auto rules = context.settings->SavedValues(RecognitionSettingsId);
    const auto seconds = rules.value(QStringLiteral("minimumPlaybackSeconds")).toInt();
    const CompletionPercents percents{.singleEpisode = rules.value(SingleEpisodePercentKey).toInt(),
                                      .episode = rules.value(EpisodePercentKey).toInt()};
    context.recognition->setPolicy(
        RecognitionPolicy::create(seconds, RecognitionPolicy::DefaultMinimumConfidence, percents)
            .value_or(RecognitionPolicy()));
}

void applyRecognitionSettings(RecognitionContext &context) {
    ApplyRecognitionRules(context);
    for (const auto *plugin : context.registry.plugins()) ApplyPluginSettings(context, plugin->Id());
}
