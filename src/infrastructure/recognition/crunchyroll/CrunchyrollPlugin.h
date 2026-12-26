#ifndef HAIKENANIME_CRUNCHYROLLPLUGIN_H
#define HAIKENANIME_CRUNCHYROLLPLUGIN_H

#include <QCoreApplication>
#include <QDateTime>
#include <QList>
#include <QString>

#include <functional>

#include "../../../application/recognition/IPlaybackPlugin.h"
#include "../../../application/recognition/PluginStatus.h"
#include "CrunchyrollAccount.h"
#include "CrunchyrollPlaybackTracker.h"
#include "ICrunchyrollBridge.h"

struct CrunchyrollPluginDependencies final {
    ICrunchyrollBridge *bridge = nullptr;
    CrunchyrollAccount *account = nullptr;
    std::function<void(int delayMs, std::function<void()>)> schedule;
    std::function<QDateTime()> clock;
    /// Diagnostic lines (never contain tokens or profiles); routed to the structured log by the composition.
    std::function<void(const QString &)> log;
};

/// Polls the watch history of the connected profile while enabled, one request at a time.
class CrunchyrollPlugin final : public IPlaybackPlugin {
    Q_DECLARE_TR_FUNCTIONS(CrunchyrollPlugin)

public:
    static constexpr int DefaultPollSeconds = 30;
    static constexpr int MinimumPollSeconds = 15;
    /// Observation counts at most 60 s between two snapshots, so slower polling would undercount playback.
    static constexpr int MaximumPollSeconds = 60;
    static constexpr int MaximumBackoffSeconds = 300;
    static constexpr int RateLimitSeconds = 300;
    static constexpr int BlockedSeconds = 900;
    static constexpr int UnauthorizedRetrySeconds = 60;
    static constexpr int ChangedFormatSeconds = 1800;
    /// Shorter failures keep the session observed.
    static constexpr int FailuresBeforeSessionEnds = 3;
    static constexpr int CrashWindowSeconds = 600;

    explicit CrunchyrollPlugin(CrunchyrollPluginDependencies dependencies);

    [[nodiscard]] QString Id() const override;
    [[nodiscard]] QString DisplayName() const override;
    [[nodiscard]] PluginCapabilities Capabilities() const override;
    [[nodiscard]] PluginSettingsSchema SettingsSchema() const override;
    void ApplySettings(const QVariantMap &values);
    /// Enabling again also retries after a failure that stopped the polling.
    void SetEnabled(bool enabled);
    [[nodiscard]] bool IsEnabled() const;
    /// Follows the account, which also carries the failures of the polling.
    [[nodiscard]] PluginStatus Status() const;
    void SetStatusChangedCallback(std::function<void()> callback);
    [[nodiscard]] IPluginAccount *Account();
    void Observe(IPlaybackObserver &observer) override;
    void TestConnection(std::function<void(const ConnectionTestResult &)> completion) override;
    void Stop() override;

    void SetPollInterval(int seconds);

private:
    enum class Activity { Idle, Waiting, Requesting };

    void NotifyStatusChanged() const;
    void Start();
    void Halt(StopReason reason);
    void Resume();
    void Poll();
    void OnHistory(CrunchyrollError error, const CrunchyrollHistory &history);
    void OnFailure(CrunchyrollError error);
    void HandleFailure(CrunchyrollError error);
    /// Ends the session and shows the reason; polling continues only when delaySeconds is positive.
    void Suspend(CrunchyrollError error, int delaySeconds);
    void ScheduleNext(int delaySeconds);
    void OnAccountConnected();
    void OnAccountDisconnected();
    void EndBridge();
    void FinishTest(quint64 test, const ConnectionTestResult &result);
    /// Goes with every shutdown of the bridge, which drops the pending answers.
    void InterruptTest();
    void ResetFailures();
    void EndSession(StopReason reason);
    void Log(const QString &message) const;
    void LogState();
    /// Only when something changed, so an idle account does not fill the log.
    void LogHistory(const QList<CrunchyrollHistoryItem> &items);
    [[nodiscard]] QDateTime Now() const;

    CrunchyrollPluginDependencies dependencies_;
    CrunchyrollPlaybackTracker tracker_;
    IPlaybackObserver *observer_ = nullptr;
    std::function<void()> statusChanged_;
    bool enabled_ = false;
    int pollSeconds_ = DefaultPollSeconds;
    Activity activity_ = Activity::Idle;
    quint64 generation_ = 0;
    /// The running bridge accepted the saved login.
    bool resumed_ = false;
    /// An empty history after this is a changed format, not a new account.
    bool hadItems_ = false;
    int networkFailures_ = 0;
    int invalidAnswers_ = 0;
    bool unauthorizedRetried_ = false;
    QList<QDateTime> crashes_;
    int nextDelaySeconds_ = 0;
    QString loggedState_;
    QString loggedHistory_;
    quint64 test_ = 0;
    std::function<void(const ConnectionTestResult &)> testCompletion_;
};

#endif // HAIKENANIME_CRUNCHYROLLPLUGIN_H
