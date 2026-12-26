#ifndef HAIKENANIME_PLUGINSTATUS_H
#define HAIKENANIME_PLUGINSTATUS_H

#include <QString>

enum class PluginStatusKind { Ready, Connecting, ActionNeeded, Unavailable };

/// Last known state of an enabled plugin, shown in the plugin list.
struct PluginStatus final {
    PluginStatusKind kind = PluginStatusKind::Ready;
    /// User-facing; never contains credentials.
    QString safeMessage;

    bool operator==(const PluginStatus &) const = default;
};

#endif // HAIKENANIME_PLUGINSTATUS_H
