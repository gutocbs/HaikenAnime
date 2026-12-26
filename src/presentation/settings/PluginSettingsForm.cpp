#include "PluginSettingsForm.h"

#include <utility>

namespace {
QString TypeName(const PluginSettingType type) {
    switch (type) {
    case PluginSettingType::Text: return QStringLiteral("text");
    case PluginSettingType::Number: return QStringLiteral("number");
    case PluginSettingType::Boolean: return QStringLiteral("boolean");
    case PluginSettingType::Selection: return QStringLiteral("selection");
    case PluginSettingType::Secret: return QStringLiteral("secret");
    case PluginSettingType::RemoteSelection: return QStringLiteral("remoteSelection");
    case PluginSettingType::RemoteMultiSelection: return QStringLiteral("remoteMultiSelection");
    }
    return QStringLiteral("text");
}
}

PluginSettingsForm::PluginSettingsForm(PluginSettingsService &settings, std::function<void(const QString &)> saved,
                                       QObject *parent)
    : QObject(parent), settings_(settings), saved_(std::move(saved)) {}

void PluginSettingsForm::SetSchema(const QString &schemaId) {
    schemaId_ = schemaId;
    ShowMessages({}, {});
}

void PluginSettingsForm::ShowMessages(const QString &error, const QString &status) {
    errorMessage_ = error;
    statusMessage_ = status;
    emit changed();
}

QVariantList PluginSettingsForm::fields() const {
    if (readOnly()) return {};
    QVariantList result;
    const auto values = settings_.values(schemaId_);
    const auto schema = Schema();
    for (const auto &field : schema.fields) {
        if (field.key == PluginEnabledKey) continue;
        QVariantList options;
        for (const auto &option : field.options) {
            options.append(QVariantMap{{QStringLiteral("value"), option.value}, {QStringLiteral("label"), option.label}});
        }
        result.append(QVariantMap{{QStringLiteral("key"), field.key},
                                  {QStringLiteral("type"), TypeName(field.type)},
                                  {QStringLiteral("label"), field.label},
                                  {QStringLiteral("description"), field.description},
                                  {QStringLiteral("required"), field.required},
                                  {QStringLiteral("value"), values.value(field.key)},
                                  {QStringLiteral("hasSecret"), field.isSecret() && settings_.hasSecret(schemaId_, field.key)},
                                  {QStringLiteral("minimum"), field.minimum.value_or(0)},
                                  {QStringLiteral("maximum"), field.maximum.value_or(1'000'000)},
                                  {QStringLiteral("options"), options},
                                  {QStringLiteral("dependsOn"), field.dependsOn}});
    }
    return result;
}

bool PluginSettingsForm::dirty() const {
    return settings_.hasUnsavedChanges(schemaId_);
}

bool PluginSettingsForm::readOnly() const {
    return !schemaId_.isEmpty() && !settings_.IsReadable(schemaId_);
}

bool PluginSettingsForm::SetValue(const QString &key, const QVariant &value) {
    const auto before = settings_.values(schemaId_);
    QString error;
    const bool accepted = settings_.setValue(schemaId_, key, value, error);
    ShowMessages(accepted ? QString() : error, {});
    ReportChanges(before);
    return accepted;
}

bool PluginSettingsForm::ClearSecret(const QString &key) {
    QString error;
    const bool cleared = settings_.clearSecret(schemaId_, key, error);
    ShowMessages(cleared ? QString() : error, cleared ? tr("Secret removed.") : QString());
    return cleared;
}

bool PluginSettingsForm::Save() {
    QString error;
    if (!settings_.save(schemaId_, error)) {
        ShowMessages(error, {});
        return false;
    }
    if (saved_) saved_(schemaId_);
    ShowMessages({}, tr("Settings saved."));
    return true;
}

void PluginSettingsForm::Discard() {
    const auto before = settings_.values(schemaId_);
    settings_.discard(schemaId_);
    ShowMessages({}, {});
    ReportChanges(before);
}

PluginSettingsSchema PluginSettingsForm::Schema() const {
    for (const auto &schema : settings_.schemas()) {
        if (schema.pluginId == schemaId_) return schema;
    }
    return {};
}

void PluginSettingsForm::ReportChanges(const QVariantMap &before) {
    const auto after = settings_.values(schemaId_);
    const auto schema = Schema();
    for (const auto &field : schema.fields) {
        if (before.value(field.key) != after.value(field.key)) emit valueChanged(field.key);
    }
}
