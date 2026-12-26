#ifndef HAIKENANIME_PLUGINSETTINGSSERVICE_H
#define HAIKENANIME_PLUGINSETTINGSSERVICE_H

#include <QHash>
#include <QList>
#include <QString>
#include <QVariantMap>

#include "IPluginSecretStore.h"
#include "IPluginSettingsRepository.h"
#include "PluginSettingsSchema.h"

/// Administers plugin schemas, validated drafts and persisted values. Secret values are write-only:
/// values() returns secretMask() for them and no error message ever contains them.
class PluginSettingsService final {
public:
    PluginSettingsService(IPluginSettingsRepository &repository, IPluginSecretStore &secrets);

    [[nodiscard]] static QString secretMask();

    /// Registers a plugin schema and loads its stored values. Rejects duplicate plugin ids. When the stored
    /// values cannot be read, returns false but still lists the plugin, which then cannot be changed.
    bool registerSchema(const PluginSettingsSchema &schema, QString &error);
    [[nodiscard]] QList<PluginSettingsSchema> schemas() const;
    /// Effective values (draft > stored > default) with secrets masked.
    [[nodiscard]] QVariantMap values(const QString &pluginId) const;
    /// Saved values or defaults, never the draft. Secret fields are absent; empty when not readable.
    [[nodiscard]] QVariantMap SavedValues(const QString &pluginId) const;
    /// False when the stored settings could not be read at startup.
    [[nodiscard]] bool IsReadable(const QString &pluginId) const;
    [[nodiscard]] bool hasSecret(const QString &pluginId, const QString &key) const;

    /// Changes the draft. Fields that depend on a changed field are cleared in the draft too.
    bool setValue(const QString &pluginId, const QString &key, const QVariant &value, QString &error);
    /// Saves only the switch; the rest of the draft and the other saved values stay as they are.
    bool SetEnabled(const QString &pluginId, bool enabled, QString &error);
    /// Validates required fields, then persists non-secret values and pending secrets.
    bool save(const QString &pluginId, QString &error);
    bool clearSecret(const QString &pluginId, const QString &key, QString &error);
    /// Drops unsaved values and secrets of the plugin.
    void discard(const QString &pluginId);
    [[nodiscard]] bool hasUnsavedChanges(const QString &pluginId) const;

private:
    struct PluginState {
        PluginSettingsSchema schema;
        QVariantMap stored;
        QVariantMap draft;
        QHash<QString, QString> pendingSecrets;
        bool readable = true;
    };

    /// Returns the plugin when it may be changed; otherwise nullptr with a message.
    PluginState *Writable(const QString &pluginId, QString &error);
    static void ClearDependents(PluginState &state, const QString &key);
    /// A value equal to the saved one leaves the draft.
    static void SetDraft(PluginState &state, const PluginSettingField &field, const QVariant &value);

    IPluginSettingsRepository &repository_;
    IPluginSecretStore &secrets_;
    QList<QString> order_;
    QHash<QString, PluginState> plugins_;
};

#endif // HAIKENANIME_PLUGINSETTINGSSERVICE_H
