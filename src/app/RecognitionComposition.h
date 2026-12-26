#ifndef HAIKENANIME_RECOGNITIONCOMPOSITION_H
#define HAIKENANIME_RECOGNITIONCOMPOSITION_H

#include <QNetworkAccessManager>
#include <QObject>
#include <QSqlDatabase>
#include <QStringList>
#include <QUrl>

#include <functional>
#include <memory>

#include "../application/media/IMediaReader.h"
#include "../application/media/PersonalListChangeService.h"
#include "../application/recognition/EpisodeRecognitionService.h"
#include "../application/recognition/IPluginSecretStore.h"
#include "../application/recognition/LocalPathEpisodeIdentifier.h"
#include "../application/recognition/PersonalListProgressWriter.h"
#include "../application/recognition/PluginRegistry.h"
#include "../application/recognition/PluginSettingsService.h"
#include "../infrastructure/database/SqlitePluginSettingsRepository.h"
#include "../infrastructure/database/SqliteMediaProgressReader.h"
#include "../infrastructure/database/SqliteRecognitionHistoryRepository.h"
#include "../infrastructure/recognition/crunchyroll/CrunchyrollAccount.h"
#include "../infrastructure/recognition/crunchyroll/CrunchyrollPlugin.h"
#include "../infrastructure/recognition/crunchyroll/ICrunchyrollBridge.h"
#include "../infrastructure/recognition/mpv/MpvPlugin.h"
#include "../infrastructure/recognition/plex/PlexPlugin.h"

/// Schema of the rules shared by every plugin; the other schemas belong to plugins.
inline const QString RecognitionSettingsId = QStringLiteral("recognition");

struct RecognitionCompositionDependencies final {
    QSqlDatabase connection;
    IMediaReader *mediaReader = nullptr;
    const PersonalListChangeService *changes = nullptr;
    /// Defaults to Windows Credential Manager.
    std::unique_ptr<IPluginSecretStore> secretStore;
    /// Defaults to detached QProcess.
    std::unique_ptr<IProcessLauncher> processLauncher;
    /// Defaults to the scripts folder of the installed mpv.
    std::unique_ptr<IMpvWindowScript> mpvWindowScript;
    /// Defaults to QtPlexHttp over the real network.
    std::unique_ptr<IPlexHttp> plexHttp;
    /// Defaults to crunchyroll-bridge.exe next to the application.
    std::unique_ptr<ICrunchyrollBridge> crunchyrollBridge;
    /// Defaults to QDesktopServices::openUrl.
    std::function<bool(const QUrl &)> openUrl;
    /// Defaults to QTimer::singleShot bound to the context lifetime.
    std::function<void(int delayMs, std::function<void()>)> schedule;
    std::function<void(const QString &)> diagnostics;
    /// Informational plugin events (session start/stop, Plex poll changes, Crunchyroll failures); never contain secrets.
    std::function<void(const QString &)> info;
    /// Called after automatic progress was saved locally (e.g. to refresh the Home screen).
    std::function<void(const Media &)> progressApplied;
};

/// Everything the episode recognition feature owns. Members are destroyed in reverse order, so the
/// pipeline (declared last) stops plugins before their dependencies go away.
struct RecognitionContext final {
    std::unique_ptr<QObject> timerOwner;
    std::unique_ptr<IPluginSecretStore> secrets;
    std::unique_ptr<SqlitePluginSettingsRepository> settingsRepository;
    std::unique_ptr<PluginSettingsService> settings;
    std::unique_ptr<SqliteRecognitionHistoryRepository> historyRepository;
    std::unique_ptr<PersonalListProgressWriter> progressWriter;
    std::unique_ptr<RecognitionHistoryService> history;
    std::unique_ptr<IMediaProgressReader> progressReader;
    std::unique_ptr<ProgressDecisionService> decisions;
    std::unique_ptr<CatalogEpisodeCandidateResolver> resolver;
    std::unique_ptr<IProcessLauncher> processLauncher;
    std::unique_ptr<IMpvWindowScript> mpvWindowScript;
    std::unique_ptr<ILocalEpisodeReader> localEpisodes;
    std::unique_ptr<ILocalFileRecognizer> fileNames;
    std::unique_ptr<LocalPathEpisodeIdentifier> localPaths;
    std::unique_ptr<QNetworkAccessManager> network;
    std::unique_ptr<IPlexHttp> plexHttp;
    std::unique_ptr<PlexApiClient> plexApi;
    std::unique_ptr<PlexAuthentication> plexAuthentication;
    std::unique_ptr<ICrunchyrollBridge> crunchyrollBridge;
    std::unique_ptr<CrunchyrollAccount> crunchyrollAccount;
    PluginRegistry registry;
    MpvPlugin *mpv = nullptr;
    /// Non-fatal problems (unreadable settings, unavailable secret store); never contain secrets.
    QStringList warnings;
    /// Receives each warning when it happens, including the ones raised after startup.
    std::function<void(const QString &)> warningSink;
    std::unique_ptr<EpisodeRecognitionService> recognition;

    [[nodiscard]] bool isMpvEnabled() const { return mpv != nullptr && mpv->IsEnabled(); }
    /// Records the warning and reports it right away.
    void Warn(const QString &message) {
        warnings.append(message);
        if (warningSink) warningSink(message);
    }
};

/// Builds and starts recognition. Never fails: problems become warnings so the app still opens.
[[nodiscard]] std::unique_ptr<RecognitionContext> createRecognitionContext(RecognitionCompositionDependencies dependencies);
/// Pushes the saved settings of one plugin into it. A plugin whose settings cannot be read stays off.
void ApplyPluginSettings(RecognitionContext &context, const QString &pluginId);
/// Pushes the saved rules (minimum playback, completion percentages) into the recognition.
void ApplyRecognitionRules(RecognitionContext &context);
/// Applies the rules and the settings of every plugin.
void applyRecognitionSettings(RecognitionContext &context);

#endif // HAIKENANIME_RECOGNITIONCOMPOSITION_H
