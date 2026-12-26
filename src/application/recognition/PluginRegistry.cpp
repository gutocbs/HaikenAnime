#include "PluginRegistry.h"

#include <algorithm>

namespace {
bool HasSwitch(const PluginSettingsSchema &schema) {
    const auto field = schema.field(PluginEnabledKey);
    return field && field->type == PluginSettingType::Boolean;
}

QString NameOf(const PluginStatusKind kind) {
    switch (kind) {
    case PluginStatusKind::Ready: return QStringLiteral("ready");
    case PluginStatusKind::Connecting: return QStringLiteral("connecting");
    case PluginStatusKind::ActionNeeded: return QStringLiteral("action-needed");
    case PluginStatusKind::Unavailable: break;
    }
    return QStringLiteral("unavailable");
}
}

bool PluginRegistry::registerPlugin(std::unique_ptr<IPlaybackPlugin> plugin) {
    if (!plugin || plugin->Id().trimmed().isEmpty() || this->plugin(plugin->Id()) != nullptr) return false;
    if (!HasSwitch(plugin->SettingsSchema())) return false;
    plugin->SetStatusChangedCallback([this, registered = plugin.get()] { OnStatusChanged(*registered); });
    plugins_.push_back(std::move(plugin));
    return true;
}

QList<IPlaybackPlugin *> PluginRegistry::plugins() const {
    QList<IPlaybackPlugin *> result;
    result.reserve(static_cast<qsizetype>(plugins_.size()));
    for (const auto &plugin : plugins_) result.append(plugin.get());
    return result;
}

IPlaybackPlugin *PluginRegistry::plugin(const QString &id) const {
    const auto found = std::find_if(plugins_.cbegin(), plugins_.cend(),
                                    [&id](const auto &candidate) { return candidate->Id() == id; });
    return found == plugins_.cend() ? nullptr : found->get();
}

QString PluginRegistry::DisplayName(const QString &id) const {
    const auto *known = plugin(id);
    return known ? known->DisplayName() : id;
}

void PluginRegistry::SetStatusChangedCallback(std::function<void(const QString &)> callback) {
    statusChanged_ = std::move(callback);
}

void PluginRegistry::SetStatusLog(std::function<void(const QString &)> log) {
    log_ = std::move(log);
}

void PluginRegistry::OnStatusChanged(const IPlaybackPlugin &plugin) {
    const auto id = plugin.Id();
    const auto line = QStringLiteral("Plugin status: id=%1 enabled=%2 state=%3")
                          .arg(id, plugin.IsEnabled() ? QStringLiteral("yes") : QStringLiteral("no"),
                               NameOf(plugin.Status().kind));
    if (loggedStatus_.value(id) != line) {
        loggedStatus_.insert(id, line);
        if (log_) log_(line);
    }
    if (statusChanged_) statusChanged_(id);
}
