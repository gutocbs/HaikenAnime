#ifndef HAIKENANIME_PLEXPLUGIN_H
#define HAIKENANIME_PLEXPLUGIN_H

#include <QCoreApplication>
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QString>

#include <functional>
#include <memory>
#include <optional>

#include "../../../application/recognition/IPlaybackPlugin.h"
#include "PlexApiClient.h"
#include "PlexAuthentication.h"

struct PlexPluginDependencies final {
    PlexApiClient *api = nullptr;
    PlexAuthentication *authentication = nullptr;
    std::function<void(int delayMs, std::function<void()>)> schedule;
    std::function<QDateTime()> clock;
    /// Diagnostic lines (never contain tokens); routed to the structured log by the composition.
    std::function<void(const QString &)> log;
    /// Told when the saved server cannot be selected; never contains tokens.
    std::function<void(const QString &)> warning;
};

/// Polls /status/sessions of the selected server and reports episodes of the selected users only.
class PlexPlugin final : public IPlaybackPlugin, public IPluginOptionsSource {
    Q_DECLARE_TR_FUNCTIONS(PlexPlugin)

public:
    static constexpr int DefaultPollSeconds = 15;
    static constexpr int MaximumPollSeconds = 60;
    /// A rejected token is retried rarely: the server token may have rotated, the account one may be revoked.
    static constexpr int UnauthorizedRetrySeconds = 300;
    /// Network hiccups shorter than this many consecutive failed polls keep sessions observed.
    static constexpr int FailuresBeforeSessionsEnd = 3;
    /// Plex metadata is structured, but the series still has to be matched to the local library.
    static constexpr double StructuredMetadataConfidence = 0.9;

    explicit PlexPlugin(PlexPluginDependencies dependencies);

    [[nodiscard]] QString Id() const override;
    [[nodiscard]] QString DisplayName() const override;
    [[nodiscard]] PluginSettingsSchema SettingsSchema() const override;
    /// Only stores the values; SetEnabled, which always follows, makes the requests.
    void ApplySettings(const QVariantMap &values) override;
    /// Enabling again also looks for the server and polls at once, even while waiting to retry.
    void SetEnabled(bool enabled) override;
    [[nodiscard]] bool IsEnabled() const override { return enabled_; }
    [[nodiscard]] PluginStatus Status() const override;
    void SetStatusChangedCallback(std::function<void()> callback) override;
    [[nodiscard]] IPluginAccount *Account() override { return dependencies_.authentication; }
    [[nodiscard]] IPluginOptionsSource *OptionsSource() override { return this; }
    /// "serverId": servers of the account. "selectedUsers": users of the server in `values`.
    void LoadOptions(const QString &key, const QVariantMap &values,
                     std::function<void(const PluginOptionsResult &)> completion) override;
    void Observe(IPlaybackObserver &observer) override;
    void TestConnection(std::function<void(const ConnectionTestResult &)> completion) override;
    void Stop() override;
    [[nodiscard]] bool isPolling() const { return polling_; }

    void setServer(const PlexServer &server);
    /// Rediscovers the account's servers and selects the one with the given id.
    void selectServer(const QString &serverId, std::function<void(bool selected, const QString &safeMessage)> completion);
    [[nodiscard]] std::optional<PlexServer> server() const { return server_; }
    void setSelectedUsers(const QSet<QString> &userIds);
    void setPollInterval(int seconds);
    [[nodiscard]] QString lastError() const { return lastError_; }

    /// One poll of the server sessions; Observe() schedules it repeatedly.
    void pollSessions();

private:
    struct TrackedSession {
        PlaybackSessionId id;
        QString episodeKey;
        EpisodeDetails details;
    };

    /// A list of servers being fetched for one account and everyone waiting for it.
    struct Discovery {
        quint64 account = 0;
        QList<std::function<void(const QString &failure)>> waiting;
    };

    /// Finds the chosen server again and polls it.
    void Start();
    void OnAccountConnected();
    void OnAccountDisconnected();
    /// Ends the sessions and drops the server found; the chosen one is remembered.
    void ForgetServer();
    /// Lists the servers of the current account into listedServers_; an empty failure means success.
    /// Calls made while a request is running share its answer.
    void DiscoverServers(std::function<void(const QString &failure)> completion);
    void LoadUsers(const PlexServer &server, std::function<void(const PluginOptionsResult &)> completion);
    /// Records what plex.tv thinks of the account token.
    void MarkAccount(PlexApiError result);
    void NotifyIfChanged();
    void scheduleNextPoll(quint64 generation, int delayMs = -1);
    void applySessions(const QList<PlexSession> &sessions);
    void stopAll(StopReason reason);
    /// Logs a failure once until the reason or the server changes, or a selection succeeds.
    void LogSelectionFailure(const QString &serverId, const QString &reason);
    void log(const QString &message) const;
    [[nodiscard]] QDateTime now() const;

    PlexPluginDependencies dependencies_;
    IPlaybackObserver *observer_ = nullptr;
    bool enabled_ = true;
    std::function<void()> statusChanged_;
    PluginStatus reportedStatus_;
    /// Changes with every login or disconnection, so late answers about the previous account are ignored.
    quint64 account_ = 0;
    std::optional<PlexServer> server_;
    /// Last list shown on the settings page; only for the current account.
    QList<PlexServer> listedServers_;
    std::shared_ptr<Discovery> discovery_;
    /// The current server already answered a poll.
    bool answered_ = false;
    QSet<QString> selectedUsers_;
    int pollSeconds_ = DefaultPollSeconds;
    QHash<QString, TrackedSession> tracked_;
    quint64 generation_ = 0;
    bool polling_ = false;
    QString lastError_;
    QString lastPollSummary_;
    QString lastSelectionFailure_;
    /// Server chosen by the user; kept while it cannot be reached so it is selected again later.
    QString wantedServerId_;
    int consecutiveFailures_ = 0;
};

#endif // HAIKENANIME_PLEXPLUGIN_H
