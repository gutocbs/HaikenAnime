#ifndef HAIKENANIME_MPVPLUGIN_H
#define HAIKENANIME_MPVPLUGIN_H

#include <QDateTime>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "../../../application/recognition/IPlaybackPlugin.h"
#include "IMpvWindowScript.h"
#include "MpvIpcClient.h"

/// Starts external programs without waiting for them.
class IProcessLauncher {
public:
    virtual ~IProcessLauncher() = default;

    virtual bool start(const QString &program, const QStringList &arguments, QString &error) = 0;
    [[nodiscard]] virtual bool canStart(const QString &program) const = 0;
};

class MpvWindowWatcher;

struct MpvLaunchOptions final {
    /// Episode known from the local library; without it the session is not reported.
    std::optional<EpisodeCandidate> candidate;
};

struct MpvPluginDependencies final {
    std::function<std::unique_ptr<IMpvTransport>()> transportFactory;
    IProcessLauncher *launcher = nullptr;
    /// Runs the callback after the delay (QTimer::singleShot in production, immediate in tests).
    std::function<void(int delayMs, std::function<void()>)> schedule;
    std::function<QDateTime()> clock;
    std::function<QString()> pipeNameFactory;
    /// Plain-text operational messages (e.g. mpv never opened its IPC pipe); optional.
    std::function<void(const QString &)> log;
    /// Routine messages, such as the duration of each session; optional.
    std::function<void(const QString &)> info;
    /// Script, open pipes and what a file is, for the windows HaikenAnime did not open; without them only
    /// launched episodes are recognized.
    IMpvWindowScript *windowScript = nullptr;
    std::function<QStringList()> listWindowPipes;
    std::function<EpisodeCandidate(const QString &path)> identify;
};

/// Recognizes episodes played in mpv through its JSON IPC: always in the mpv that HaikenAnime launches and,
/// when the person asks for it, in the windows opened by anything else.
class MpvPlugin final : public IPlaybackPlugin {
public:
    // mpv on a cold start (or a slow disk) can take several seconds to open its IPC pipe: ~15 s in total.
    static constexpr int ConnectionAttempts = 60;
    static constexpr int ConnectionRetryDelayMs = 250;
    static constexpr int PauseObserverId = 1;
    static constexpr int TimePositionObserverId = 2;
    static constexpr int PathObserverId = 3;
    static constexpr int MediaTitleObserverId = 4;
    static constexpr int DurationObserverId = 5;

    explicit MpvPlugin(MpvPluginDependencies dependencies);
    ~MpvPlugin() override;

    [[nodiscard]] QString Id() const override;
    [[nodiscard]] QString DisplayName() const override;
    [[nodiscard]] PluginSettingsSchema SettingsSchema() const override;
    void ApplySettings(const QVariantMap &values) override;
    void SetEnabled(bool enabled) override;
    [[nodiscard]] bool IsEnabled() const override;
    [[nodiscard]] PluginStatus Status() const override;
    void SetStatusChangedCallback(std::function<void()> callback) override;
    void Observe(IPlaybackObserver &observer) override;
    void TestConnection(std::function<void(const ConnectionTestResult &)> completion) override;
    void Stop() override;

    void setExecutable(const QString &executable);
    /// Starts mpv with --input-ipc-server and returns the session it will report once IPC connects.
    std::optional<PlaybackSession> launchEpisode(const QString &filePath, const MpvLaunchOptions &options,
                                                 QString &error);

private:
    struct ActiveSession;

    void connectWithRetry(int attempt);
    void onConnected();
    void onPropertyChanged(const QString &name, const QJsonValue &data);
    void finishSession(StopReason reason);
    [[nodiscard]] PluginStatus CurrentStatus() const;
    /// Looks for the executable again and returns whether everything is ready.
    bool RefreshStatus();
    /// Installs or removes the window script and starts or ends the observation, as the settings say.
    void UpdateWindows();
    void ObserveWindows();
    [[nodiscard]] bool WantsWindows() const;
    [[nodiscard]] QDateTime now() const;

    MpvPluginDependencies dependencies_;
    IPlaybackObserver *observer_ = nullptr;
    QString executable_ = QStringLiteral("mpv");
    bool enabled_ = false;
    /// Unknown until the settings are applied; the script is not removed before that.
    std::optional<bool> recognizeWindows_;
    /// Why the script is not as the settings say; empty when it is.
    QString scriptProblem_;
    PluginStatus status_;
    std::function<void()> statusChanged_;
    std::unique_ptr<ActiveSession> active_;
    /// Replaced sessions stay alive until the next launch: their transport may still be
    /// delivering callbacks when they are replaced.
    std::vector<std::unique_ptr<ActiveSession>> retired_;
    /// Null when the dependencies of external windows are missing.
    std::unique_ptr<MpvWindowWatcher> windows_;
};

#endif // HAIKENANIME_MPVPLUGIN_H
