#include "MpvPlugin.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QUuid>

#include <utility>

#include "MpvSessionReporter.h"
#include "MpvWindowWatcher.h"

struct MpvPlugin::ActiveSession {
    ActiveSession(MpvSessionReporter::Dependencies dependencies, PlaybackSession session, EpisodeCandidate candidate,
                  QString pipe)
        : reporter(std::move(dependencies), std::move(session), std::move(candidate)), pipeName(std::move(pipe)) {}

    MpvSessionReporter reporter;
    QString pipeName;
    std::unique_ptr<IMpvTransport> transport;
    std::unique_ptr<MpvIpcClient> client;
};

namespace {
const auto PluginId = QStringLiteral("mpv");
const auto RecognizeWindowsKey = QStringLiteral("recognizeWindows");
}

MpvPlugin::MpvPlugin(MpvPluginDependencies dependencies) : dependencies_(std::move(dependencies)) {
    if (dependencies_.windowScript == nullptr || !dependencies_.transportFactory || !dependencies_.schedule
        || !dependencies_.listWindowPipes || !dependencies_.identify) {
        return;
    }
    windows_ = std::make_unique<MpvWindowWatcher>(MpvWindowWatcherDependencies{
        .transportFactory = dependencies_.transportFactory,
        .schedule = dependencies_.schedule,
        .clock = [this] { return now(); },
        .listPipes = dependencies_.listWindowPipes,
        .identify = dependencies_.identify,
        .info = dependencies_.info});
}

MpvPlugin::~MpvPlugin() {
    observer_ = nullptr;
    if (active_ && active_->client) active_->client->close();
}

QString MpvPlugin::Id() const {
    return PluginId;
}

QString MpvPlugin::DisplayName() const {
    return QStringLiteral("mpv");
}

PluginSettingsSchema MpvPlugin::SettingsSchema() const {
    return {.pluginId = PluginId,
            .displayName = DisplayName(),
            .fields = {{.key = PluginEnabledKey,
                        .type = PluginSettingType::Boolean,
                        .label = QCoreApplication::translate("MpvPlugin", "Open episodes in mpv"),
                        .description = QCoreApplication::translate(
                            "MpvPlugin", "When disabled, episodes open in the default application without recognition."),
                        .defaultValue = false},
                       {.key = QStringLiteral("executablePath"),
                        .type = PluginSettingType::Text,
                        .label = QCoreApplication::translate("MpvPlugin", "mpv executable"),
                        .description = QCoreApplication::translate(
                            "MpvPlugin", "Program used to play episodes with automatic recognition."),
                        .required = true,
                        .defaultValue = QStringLiteral("mpv")},
                       {.key = RecognizeWindowsKey,
                        .type = PluginSettingType::Boolean,
                        .label = QCoreApplication::translate("MpvPlugin", "Recognize mpv opened outside Haiken"),
                        .description = QCoreApplication::translate(
                            "MpvPlugin",
                            "Adds a small script to the mpv settings folder, and mpv loads it by itself. "
                            "Windows already open are recognized after you reopen them. "
                            "Turning this off removes the script."),
                        .defaultValue = false}}};
}

void MpvPlugin::ApplySettings(const QVariantMap &values) {
    setExecutable(values.value(QStringLiteral("executablePath")).toString());
    recognizeWindows_ = values.value(RecognizeWindowsKey).toBool();
    if (enabled_) RefreshStatus();
}

void MpvPlugin::SetEnabled(const bool enabled) {
    const bool changed = enabled_ != enabled;
    const auto previous = status_;
    enabled_ = enabled;
    UpdateWindows();
    if (enabled) {
        status_ = CurrentStatus();
    } else {
        finishSession(StopReason::Closed);
    }
    if ((changed || status_ != previous) && statusChanged_) statusChanged_();
}

bool MpvPlugin::IsEnabled() const {
    return enabled_;
}

PluginStatus MpvPlugin::Status() const {
    return status_;
}

void MpvPlugin::SetStatusChangedCallback(std::function<void()> callback) {
    statusChanged_ = std::move(callback);
}

void MpvPlugin::UpdateWindows() {
    if (!windows_) return;
    QString error;
    scriptProblem_.clear();
    if (WantsWindows()) {
        if (!dependencies_.windowScript->Install(executable_, error)) {
            scriptProblem_ = QCoreApplication::translate(
                "MpvPlugin", "The script could not be added to the mpv settings folder.");
            if (dependencies_.log) {
                dependencies_.log(QStringLiteral("The mpv window script could not be installed: %1").arg(error));
            }
        }
        ObserveWindows();
        return;
    }
    windows_->Stop();
    // Also without an installation in this run: a previous removal may have failed.
    if (!recognizeWindows_ || dependencies_.windowScript->Remove(executable_, error)) return;
    scriptProblem_ = QCoreApplication::translate(
        "MpvPlugin", "The script could not be removed from the mpv settings folder.");
    if (dependencies_.log) {
        dependencies_.log(QStringLiteral("The mpv window script could not be removed: %1").arg(error));
    }
}

bool MpvPlugin::WantsWindows() const {
    return enabled_ && recognizeWindows_.value_or(false);
}

void MpvPlugin::ObserveWindows() {
    if (WantsWindows() && observer_ != nullptr) windows_->Start(*observer_);
}

PluginStatus MpvPlugin::CurrentStatus() const {
    if (dependencies_.launcher == nullptr || !dependencies_.launcher->canStart(executable_)) {
        return {PluginStatusKind::ActionNeeded, QCoreApplication::translate("MpvPlugin", "mpv was not found.")};
    }
    if (!scriptProblem_.isEmpty()) return {PluginStatusKind::ActionNeeded, scriptProblem_};
    return {PluginStatusKind::Ready, QCoreApplication::translate("MpvPlugin", "Ready")};
}

bool MpvPlugin::RefreshStatus() {
    const auto previous = std::exchange(status_, CurrentStatus());
    if (status_ != previous && statusChanged_) statusChanged_();
    return status_.kind == PluginStatusKind::Ready;
}

void MpvPlugin::Observe(IPlaybackObserver &observer) {
    observer_ = &observer;
    ObserveWindows();
}

void MpvPlugin::TestConnection(std::function<void(const ConnectionTestResult &)> completion) {
    const bool ready = RefreshStatus();
    const auto problem = scriptProblem_.isEmpty()
                             ? QCoreApplication::translate("MpvPlugin", "mpv executable was not found.")
                             : status_.safeMessage;
    completion({.succeeded = ready,
                .safeMessage = ready ? QCoreApplication::translate("MpvPlugin", "mpv is available.") : problem});
}

void MpvPlugin::Stop() {
    // The script stays: the option is still on, and mpv may open before HaikenAnime does.
    if (windows_) windows_->Stop();
    finishSession(StopReason::Closed);
}

void MpvPlugin::setExecutable(const QString &executable) {
    executable_ = executable.trimmed().isEmpty() ? QStringLiteral("mpv") : executable.trimmed();
}

std::optional<PlaybackSession> MpvPlugin::launchEpisode(const QString &filePath, const MpvLaunchOptions &options,
                                                        QString &error) {
    error.clear();
    if (!options.candidate.has_value()) {
        error = QStringLiteral("Automatic recognition needs an episode identified in the local library.");
        return std::nullopt;
    }
    if (dependencies_.launcher == nullptr || !dependencies_.transportFactory) {
        error = QStringLiteral("mpv integration is not configured.");
        return std::nullopt;
    }
    const auto pipeName = dependencies_.pipeNameFactory
        ? dependencies_.pipeNameFactory()
        : QStringLiteral("haikenanime-mpv-%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    // Without --input-ipc-server mpv cannot be observed, so the argument is not optional.
    const QStringList arguments{QStringLiteral(R"(--input-ipc-server=\\.\pipe\)") + pipeName, QStringLiteral("--"),
                                filePath};
    if (!dependencies_.launcher->start(executable_, arguments, error)) {
        if (error.isEmpty()) error = QStringLiteral("mpv could not be started.");
        return std::nullopt;
    }

    retired_.clear();
    if (active_) {
        finishSession(StopReason::Replaced);
        retired_.push_back(std::move(active_));
    }

    PlaybackSession session{.id = PlaybackSessionId::create(PluginId, pipeName).value(),
                            .userId = QStringLiteral("local"),
                            .deviceId = QStringLiteral("local-mpv"),
                            .title = QFileInfo(filePath).fileName(),
                            .filePath = filePath,
                            .startedAt = now(),
                            .details = {.sourceTitle = QFileInfo(filePath).fileName()}};
    active_ = std::make_unique<ActiveSession>(
        MpvSessionReporter::Dependencies{.observer = [this] { return observer_; },
                                         .clock = [this] { return now(); },
                                         .info = dependencies_.info},
        session, *options.candidate, pipeName);
    auto *active = active_.get();
    active->transport = dependencies_.transportFactory();
    active->client = std::make_unique<MpvIpcClient>(
        *active->transport,
        MpvIpcCallbacks{
            .propertyChanged = [this, active](const QString &name, const QJsonValue &data) {
                if (active_.get() == active) onPropertyChanged(name, data);
            },
            .fileEnded = [this, active](const QString &reason) {
                if (active_.get() == active) finishSession(StopReasonForMpvEndFile(reason));
            },
            .shutdown = [this, active] {
                if (active_.get() == active) finishSession(StopReason::Closed);
            },
            .disconnected = [this, active] {
                if (active_.get() == active) finishSession(StopReason::Closed);
            },
        });
    connectWithRetry(0);
    return session;
}

void MpvPlugin::connectWithRetry(const int attempt) {
    auto *active = active_.get();
    if (active == nullptr || active->reporter.IsFinished()) return;
    active->client->connect(active->pipeName, [this, active, attempt](const bool connected) {
        if (active_.get() != active || active->reporter.IsFinished()) return;
        if (connected) {
            onConnected();
            return;
        }
        if (attempt + 1 >= ConnectionAttempts) {
            // mpv never exposed IPC: the session is not trustworthy and is never reported.
            active->reporter.Finish(StopReason::Unavailable);
            if (dependencies_.log) {
                dependencies_.log(QStringLiteral("mpv did not open its IPC pipe within %1 s; '%2' will not be recognized.")
                                      .arg(ConnectionAttempts * ConnectionRetryDelayMs / 1000)
                                      .arg(active->reporter.Session().title));
            }
            return;
        }
        const auto retry = [this, active, attempt] {
            if (active_.get() == active) connectWithRetry(attempt + 1);
        };
        if (dependencies_.schedule) {
            dependencies_.schedule(ConnectionRetryDelayMs, retry);
        } else {
            retry();
        }
    });
}

void MpvPlugin::onConnected() {
    auto *active = active_.get();
    active->client->observeProperty(PauseObserverId, QStringLiteral("pause"));
    active->client->observeProperty(TimePositionObserverId, QStringLiteral("time-pos"));
    active->client->observeProperty(PathObserverId, QStringLiteral("path"));
    active->client->observeProperty(MediaTitleObserverId, QStringLiteral("media-title"));
    active->client->observeProperty(DurationObserverId, QStringLiteral("duration"));
    active->reporter.Start();
}

void MpvPlugin::onPropertyChanged(const QString &name, const QJsonValue &data) {
    if (!active_) return;
    if (name == QStringLiteral("path")) {
        const auto path = data.toString();
        if (!path.isEmpty() && !IsSameMpvFile(path, active_->reporter.Session().filePath)) finishSession(StopReason::Replaced);
        return;
    }
    active_->reporter.OnProperty(name, data);
}

void MpvPlugin::finishSession(const StopReason reason) {
    auto *active = active_.get();
    if (active == nullptr || active->reporter.IsFinished()) return;
    active->reporter.Finish(reason);
    if (active->client) active->client->close();
}

QDateTime MpvPlugin::now() const {
    return dependencies_.clock ? dependencies_.clock() : QDateTime::currentDateTimeUtc();
}
