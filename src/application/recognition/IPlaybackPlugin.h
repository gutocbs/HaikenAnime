#ifndef HAIKENANIME_IPLAYBACKPLUGIN_H
#define HAIKENANIME_IPLAYBACKPLUGIN_H

#include <QFlags>
#include <QString>
#include <QVariantMap>

#include <functional>

#include "../../domain/recognition/EpisodeCandidate.h"
#include "../../domain/recognition/PlaybackSession.h"
#include "IPluginAccount.h"
#include "IPluginOptionsSource.h"
#include "PluginSettingsSchema.h"
#include "PluginStatus.h"

/// Optional actions the plugin settings screen offers (login in the browser, connection test, user list, account).
enum class PluginCapability {
    BrowserAuthentication = 0x01,
    ConnectionTest = 0x02,
    UserSelection = 0x04,
    AccountConnection = 0x08,
};
Q_DECLARE_FLAGS(PluginCapabilities, PluginCapability)
Q_DECLARE_OPERATORS_FOR_FLAGS(PluginCapabilities)

struct ConnectionTestResult final {
    bool succeeded = false;
    /// User-facing message; never contains credentials.
    QString safeMessage;
};

/// Receives normalized playback events. Plugins report what they observe; they never decide progress.
class IPlaybackObserver {
public:
    virtual ~IPlaybackObserver() = default;

    virtual void onSessionStarted(const PlaybackSession &session, const EpisodeCandidate &candidate) = 0;
    virtual void onSessionUpdated(const PlaybackSessionId &sessionId, const PlaybackSnapshot &snapshot) = 0;
    virtual void onSessionStopped(const PlaybackSessionId &sessionId, StopReason reason) = 0;
    /// Episode data changed for an active session (e.g. a later Plex poll); optional for observers.
    virtual void onSessionDetailsChanged(const PlaybackSessionId &, const EpisodeDetails &) {}
};

/// Internal player integration (mpv, Plex, Crunchyroll) compiled with the application. The settings screen
/// and the startup know every plugin only through this interface; PluginContractTests checks the promises.
class IPlaybackPlugin {
public:
    virtual ~IPlaybackPlugin() = default;

    [[nodiscard]] virtual QString Id() const = 0;
    [[nodiscard]] virtual QString DisplayName() const = 0;
    [[nodiscard]] virtual PluginCapabilities Capabilities() const = 0;
    /// Must have a Boolean field named PluginEnabledKey.
    [[nodiscard]] virtual PluginSettingsSchema SettingsSchema() const = 0;
    /// Receives the saved values. SetEnabled always follows, so nothing has to be requested here.
    virtual void ApplySettings(const QVariantMap &values) = 0;
    /// Disabling ends the active sessions and every request of the observation. Enabling an enabled plugin
    /// tries again after a failure.
    virtual void SetEnabled(bool enabled) = 0;
    [[nodiscard]] virtual bool IsEnabled() const = 0;
    /// Last known state, without contacting any service. Only meaningful while enabled.
    [[nodiscard]] virtual PluginStatus Status() const = 0;
    /// Called when IsEnabled(), Status() or the account may have changed.
    virtual void SetStatusChangedCallback(std::function<void()> callback) = 0;
    /// Optional: the login of the plugin, owned by it or by the composition.
    [[nodiscard]] virtual IPluginAccount *Account() { return nullptr; }
    /// Optional: required when the schema has remote fields.
    [[nodiscard]] virtual IPluginOptionsSource *OptionsSource() { return nullptr; }
    /// Starts reporting sessions to the observer, which must outlive the plugin or a call to Stop().
    virtual void Observe(IPlaybackObserver &observer) = 0;
    /// Always answers once, even when the plugin stops meanwhile.
    virtual void TestConnection(std::function<void(const ConnectionTestResult &)> completion) = 0;
    /// Stops polling/IPC and releases resources. Safe to call more than once.
    virtual void Stop() = 0;
};

#endif // HAIKENANIME_IPLAYBACKPLUGIN_H
