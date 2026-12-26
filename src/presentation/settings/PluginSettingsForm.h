#ifndef HAIKENANIME_PLUGINSETTINGSFORM_H
#define HAIKENANIME_PLUGINSETTINGSFORM_H

#include <QObject>
#include <QString>
#include <QVariantList>

#include <functional>

#include "../../application/recognition/PluginSettingsService.h"

/// Fields, draft and messages of one schema. The switch is not a field: it is saved at once, outside the form.
class PluginSettingsForm final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList fields READ fields NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY changed)

public:
    /// `saved` runs after each successful Save, with the id of the schema.
    PluginSettingsForm(PluginSettingsService &settings, std::function<void(const QString &schemaId)> saved,
                       QObject *parent = nullptr);

    /// An empty id leaves the form without fields. Drafts stay in the service.
    void SetSchema(const QString &schemaId);
    [[nodiscard]] QString schemaId() const { return schemaId_; }
    void ShowMessages(const QString &error, const QString &status);

    [[nodiscard]] QVariantList fields() const;
    [[nodiscard]] bool dirty() const;
    /// The stored settings could not be read: nothing is shown or saved, so they are not overwritten.
    [[nodiscard]] bool readOnly() const;
    [[nodiscard]] QString errorMessage() const { return errorMessage_; }
    [[nodiscard]] QString statusMessage() const { return statusMessage_; }

    Q_INVOKABLE bool SetValue(const QString &key, const QVariant &value);
    Q_INVOKABLE bool ClearSecret(const QString &key);
    Q_INVOKABLE bool Save();
    Q_INVOKABLE void Discard();

signals:
    void changed();
    /// The value on screen is another one, including fields cleared because they depend on the edited one.
    void valueChanged(const QString &key);

private:
    [[nodiscard]] PluginSettingsSchema Schema() const;
    void ReportChanges(const QVariantMap &before);

    PluginSettingsService &settings_;
    std::function<void(const QString &)> saved_;
    QString schemaId_;
    QString errorMessage_;
    QString statusMessage_;
};

#endif // HAIKENANIME_PLUGINSETTINGSFORM_H
