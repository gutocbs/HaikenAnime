#ifndef HAIKENANIME_IPLUGINACCOUNT_H
#define HAIKENANIME_IPLUGINACCOUNT_H

#include <QString>

#include <functional>

enum class PluginAccountState { Disconnected, Connecting, Connected, NeedsLogin, Unavailable };

/// Account of a plugin that declares PluginCapability::AccountConnection, shown by the settings screen.
class IPluginAccount {
public:
    virtual ~IPluginAccount() = default;

    [[nodiscard]] virtual PluginAccountState State() const = 0;
    /// Name of the connected account; empty when unknown.
    [[nodiscard]] virtual QString DisplayName() const = 0;
    /// User-facing explanation of the state; never contains credentials. May be empty.
    [[nodiscard]] virtual QString SafeMessage() const = 0;
    /// Starts the login. No-op while one is in progress.
    virtual void ConnectAccount() = 0;
    virtual void CancelConnect() = 0;
    /// Removes the stored login; on failure returns false and keeps it.
    virtual bool DisconnectAccount(QString &error) = 0;
    /// Called after the state, name or message changed.
    virtual void SetChangedCallback(std::function<void()> callback) = 0;
};

#endif // HAIKENANIME_IPLUGINACCOUNT_H
