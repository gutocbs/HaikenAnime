#ifndef HAIKENANIME_PLUGINSETTINGSCONTROLLER_H
#define HAIKENANIME_PLUGINSETTINGSCONTROLLER_H

#include <QHash>
#include <QObject>
#include <QString>
#include <QVariantList>

#include <functional>

#include "../../application/recognition/PluginRegistry.h"
#include "../../application/recognition/PluginSettingsService.h"
#include "PluginSettingsForm.h"

/// List of plugins and the page of the open one. Knows plugins only through their interfaces, so a new plugin
/// needs no change here. The settings, the registry and its plugins must outlive the controller.
class PluginSettingsController final : public QObject {
    Q_OBJECT
    /// {id, displayName, enabled, readable, state, statusText, unsaved, error}; state is "off", "ready",
    /// "connecting", "actionNeeded" or "unavailable".
    Q_PROPERTY(QVariantList plugins READ plugins NOTIFY changed)
    /// The entry of the open plugin with {hasAccount, enabledLabel, enabledDescription}; empty on the list.
    Q_PROPERTY(QVariantMap openPlugin READ openPlugin NOTIFY changed)
    /// PluginSettingsForm of the open plugin.
    Q_PROPERTY(QObject *page READ page CONSTANT)
    /// PluginSettingsForm of the rules shared by every plugin.
    Q_PROPERTY(QObject *rules READ rules CONSTANT)
    /// "disconnected", "connecting", "connected", "needsLogin" or "unavailable".
    Q_PROPERTY(QString accountState READ accountState NOTIFY changed)
    Q_PROPERTY(QString accountName READ accountName NOTIFY changed)
    Q_PROPERTY(QString accountMessage READ accountMessage NOTIFY changed)
    /// A connection test of the open plugin is running.
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    /// Field key -> {state, message, items: [{id, name, selected, available}]}; state is "loading", "ready",
    /// "failed" or "waiting" (for the account or for the field it depends on).
    Q_PROPERTY(QVariantMap remoteOptions READ remoteOptions NOTIFY changed)

public:
    /// `settingsApplied` runs after settings were saved, with the id of the plugin or `rulesSchemaId`.
    /// `warning` receives technical details that the screen does not show.
    PluginSettingsController(PluginSettingsService &settings, PluginRegistry &registry, const QString &rulesSchemaId,
                             std::function<void(const QString &schemaId)> settingsApplied,
                             std::function<void(const QString &)> warning = {}, QObject *parent = nullptr);
    ~PluginSettingsController() override;

    [[nodiscard]] QVariantList plugins() const;
    [[nodiscard]] QVariantMap openPlugin() const;
    [[nodiscard]] QObject *page() const { return page_; }
    [[nodiscard]] QObject *rules() const { return rules_; }
    [[nodiscard]] QString accountState() const;
    [[nodiscard]] QString accountName() const;
    [[nodiscard]] QString accountMessage() const;
    [[nodiscard]] bool busy() const { return busy_; }
    [[nodiscard]] QVariantMap remoteOptions() const;

    Q_INVOKABLE void OpenPlugin(const QString &pluginId);
    /// Goes back to the list; the draft of the page is kept.
    Q_INVOKABLE void ClosePlugin();
    /// Saves and applies the switch at once.
    Q_INVOKABLE bool SetEnabled(const QString &pluginId, bool enabled);
    Q_INVOKABLE void Connect();
    Q_INVOKABLE void CancelConnect();
    Q_INVOKABLE void Disconnect();
    Q_INVOKABLE void TestConnection();
    /// Loads the options of a remote field again, e.g. after a failure.
    Q_INVOKABLE void LoadOptions(const QString &key);
    Q_INVOKABLE void SetOptionSelected(const QString &key, const QString &optionId, bool selected);

signals:
    void changed();

private:
    struct RemoteField {
        QString state;
        QString message;
        QList<PluginSettingOption> options;
        /// Only the answer to the last request of the field counts.
        quint64 request = 0;
    };

    void ShowPage(const QString &pluginId);
    void OnPageSaved(const QString &pluginId);
    void OnPluginChanged(const QString &pluginId);
    void OnValueChanged(const QString &key);
    void LoadAllOptions();
    void Load(const PluginSettingField &field);
    /// Why the options cannot be requested yet; empty when they can.
    [[nodiscard]] QString MissingFor(const PluginSettingField &field) const;
    [[nodiscard]] bool IsAccountUsable() const;
    [[nodiscard]] QVariantMap Describe(const IPlaybackPlugin &plugin) const;
    /// Null on the list.
    [[nodiscard]] IPlaybackPlugin *Open() const { return registry_.plugin(openId_); }
    [[nodiscard]] IPluginAccount *OpenAccount() const;
    /// Remote fields of the open plugin; none when it cannot load options or its settings are unreadable.
    [[nodiscard]] QList<PluginSettingField> RemoteFields() const;
    [[nodiscard]] QStringList SelectedIds(const PluginSettingField &field) const;

    PluginSettingsService &settings_;
    PluginRegistry &registry_;
    std::function<void(const QString &)> settingsApplied_;
    std::function<void(const QString &)> warning_;
    PluginSettingsForm *page_;
    PluginSettingsForm *rules_;
    QString openId_;
    /// Plugin id -> why its switch could not be saved.
    QHash<QString, QString> switchErrors_;
    QHash<QString, RemoteField> remote_;
    quint64 requests_ = 0;
    bool accountUsable_ = false;
    quint64 test_ = 0;
    bool busy_ = false;
};

#endif // HAIKENANIME_PLUGINSETTINGSCONTROLLER_H
