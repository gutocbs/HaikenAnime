#ifndef HAIKENANIME_PLUGINREGISTRY_H
#define HAIKENANIME_PLUGINREGISTRY_H

#include <QHash>
#include <QList>
#include <QString>

#include <functional>
#include <memory>
#include <vector>

#include "IPlaybackPlugin.h"

/// Owns the internal playback plugins, in registration order.
class PluginRegistry final {
public:
    PluginRegistry() = default;
    // The plugins report to this address.
    PluginRegistry(const PluginRegistry &) = delete;
    PluginRegistry &operator=(const PluginRegistry &) = delete;

    /// Rejects null plugins, blank ids, duplicate ids and schemas without the "enabled" switch.
    bool registerPlugin(std::unique_ptr<IPlaybackPlugin> plugin);
    [[nodiscard]] QList<IPlaybackPlugin *> plugins() const;
    [[nodiscard]] IPlaybackPlugin *plugin(const QString &id) const;
    /// Name to show for an id stored in the history; the id itself when no such plugin exists.
    [[nodiscard]] QString DisplayName(const QString &id) const;
    /// Called with the id of the plugin whose switch, state or account may have changed.
    void SetStatusChangedCallback(std::function<void(const QString &pluginId)> callback);
    /// Receives one line per change of the switch or state, never the message shown to the user.
    void SetStatusLog(std::function<void(const QString &)> log);

private:
    void OnStatusChanged(const IPlaybackPlugin &plugin);

    std::function<void(const QString &)> statusChanged_;
    std::function<void(const QString &)> log_;
    QHash<QString, QString> loggedStatus_;
    /// Last, so the plugins go away before what they report to.
    std::vector<std::unique_ptr<IPlaybackPlugin>> plugins_;
};

#endif // HAIKENANIME_PLUGINREGISTRY_H
