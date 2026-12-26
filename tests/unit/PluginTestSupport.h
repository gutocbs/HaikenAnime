#ifndef HAIKENANIME_PLUGINTESTSUPPORT_H
#define HAIKENANIME_PLUGINTESTSUPPORT_H

#include <QHash>
#include <QStringList>

#include <utility>

#include "../../src/application/recognition/IPlaybackPlugin.h"
#include "../../src/application/recognition/IPluginSecretStore.h"
#include "../../src/application/recognition/IPluginSettingsRepository.h"

class MemoryPluginSettings final : public IPluginSettingsRepository {
public:
    bool read(const QString &pluginId, QVariantMap &values, QString &error) override {
        error = unreadable.contains(pluginId) ? QStringLiteral("unreadable") : QString();
        values = stored.value(pluginId);
        return error.isEmpty();
    }
    bool replace(const QString &pluginId, const QVariantMap &values, QString &error) override {
        error = failWrites ? QStringLiteral("disk full") : QString();
        if (!failWrites) stored.insert(pluginId, values);
        return !failWrites;
    }

    QHash<QString, QVariantMap> stored;
    QStringList unreadable;
    bool failWrites = false;
};

class MemoryPluginSecrets final : public IPluginSecretStore {
public:
    [[nodiscard]] bool hasSecret(const QString &pluginId, const QString &key) const override {
        return values.contains(pluginId + QLatin1Char('/') + key);
    }
    bool readSecret(const QString &pluginId, const QString &key, QString &value, QString &) override {
        value = values.value(pluginId + QLatin1Char('/') + key);
        return hasSecret(pluginId, key);
    }
    bool writeSecret(const QString &pluginId, const QString &key, const QString &value, QString &) override {
        values.insert(pluginId + QLatin1Char('/') + key, value);
        return true;
    }
    bool clearSecret(const QString &pluginId, const QString &key, QString &) override {
        values.remove(pluginId + QLatin1Char('/') + key);
        return true;
    }

    QHash<QString, QString> values;
};

class FakeAccount final : public IPluginAccount {
public:
    [[nodiscard]] PluginAccountState State() const override { return currentState; }
    [[nodiscard]] QString DisplayName() const override { return QStringLiteral("Ana"); }
    [[nodiscard]] QString SafeMessage() const override { return QStringLiteral("Reason"); }
    void ConnectAccount() override { calls.append(QStringLiteral("connect")); }
    void CancelConnect() override { calls.append(QStringLiteral("cancel")); }
    bool DisconnectAccount(QString &error) override {
        calls.append(QStringLiteral("disconnect"));
        error = disconnectError;
        return error.isEmpty();
    }
    void SetChangedCallback(std::function<void()> callback) override { changed = std::move(callback); }

    PluginAccountState currentState = PluginAccountState::Connected;
    QString disconnectError;
    QStringList calls;
    std::function<void()> changed;
};

/// Answers only when the test says so.
class FakeOptionsSource final : public IPluginOptionsSource {
public:
    struct Request {
        QString key;
        QVariantMap values;
        std::function<void(const PluginOptionsResult &)> completion;
    };

    void LoadOptions(const QString &key, const QVariantMap &values,
                     std::function<void(const PluginOptionsResult &)> completion) override {
        requests.append({key, values, std::move(completion)});
    }

    QList<Request> requests;
};

/// Plugin without a player: the test sets the state and the optional parts and reads what it received.
class FakePlugin : public IPlaybackPlugin {
public:
    explicit FakePlugin(QString pluginId) : schema{.pluginId = std::move(pluginId)} {
        schema.displayName = schema.pluginId;
        schema.fields = {{.key = PluginEnabledKey,
                          .type = PluginSettingType::Boolean,
                          .label = QStringLiteral("Enabled"),
                          .defaultValue = true}};
    }

    [[nodiscard]] QString Id() const override { return schema.pluginId; }
    [[nodiscard]] QString DisplayName() const override { return schema.displayName; }
    [[nodiscard]] PluginSettingsSchema SettingsSchema() const override { return schema; }
    void ApplySettings(const QVariantMap &values) override { applied.append(values); }
    void SetEnabled(const bool value) override {
        enabled = value;
        ReportStatus(status);
    }
    [[nodiscard]] bool IsEnabled() const override { return enabled; }
    [[nodiscard]] PluginStatus Status() const override { return status; }
    void SetStatusChangedCallback(std::function<void()> callback) override { statusChanged = std::move(callback); }
    [[nodiscard]] IPluginAccount *Account() override { return account; }
    [[nodiscard]] IPluginOptionsSource *OptionsSource() override { return options; }
    void Observe(IPlaybackObserver &) override {}
    void TestConnection(std::function<void(const ConnectionTestResult &)> completion) override {
        if (holdTests) {
            heldTests.append(std::move(completion));
        } else {
            completion(testResult);
        }
    }
    void Stop() override {}

    void ReportStatus(const PluginStatus &value) {
        status = value;
        if (statusChanged) statusChanged();
    }

    PluginSettingsSchema schema;
    IPluginAccount *account = nullptr;
    IPluginOptionsSource *options = nullptr;
    bool enabled = true;
    PluginStatus status;
    ConnectionTestResult testResult;
    bool holdTests = false;
    QList<std::function<void(const ConnectionTestResult &)>> heldTests;
    QList<QVariantMap> applied;
    std::function<void()> statusChanged;
};

#endif // HAIKENANIME_PLUGINTESTSUPPORT_H
