#ifndef HAIKENANIME_CRUNCHYROLLTESTSUPPORT_H
#define HAIKENANIME_CRUNCHYROLLTESTSUPPORT_H

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <utility>

#include "../../src/application/recognition/IPluginSecretStore.h"
#include "../../src/infrastructure/recognition/crunchyroll/ICrunchyrollBridge.h"

/// Records requests and answers them only when the test says so.
class FakeCrunchyrollBridge final : public ICrunchyrollBridge {
public:
    [[nodiscard]] bool isAvailable() const override { return available; }
    void login(LoginCallback completion) override {
        requests.append(QStringLiteral("login"));
        logins.append(std::move(completion));
    }
    void cancelLogin() override { requests.append(QStringLiteral("cancelLogin")); }
    void resume(const CrunchyrollSession &session, LoginCallback completion) override {
        requests.append(QStringLiteral("resume"));
        resumedSession = session;
        resumes.append(std::move(completion));
    }
    void history(HistoryCallback completion) override {
        requests.append(QStringLiteral("history"));
        histories.append(std::move(completion));
    }
    /// Keeps the callbacks, so tests can also deliver answers that arrive too late.
    void shutdown() override { requests.append(QStringLiteral("shutdown")); }

    void AnswerLogin(const CrunchyrollError error, const CrunchyrollLogin &login = {}) {
        logins.takeFirst()(error, login);
    }
    void AnswerResume(const CrunchyrollError error, const CrunchyrollLogin &login = {}) {
        resumes.takeFirst()(error, login);
    }
    void AnswerHistory(const CrunchyrollError error, const CrunchyrollHistory &history = {}) {
        histories.takeFirst()(error, history);
    }

    bool available = true;
    QStringList requests;
    CrunchyrollSession resumedSession;
    QList<LoginCallback> logins;
    QList<LoginCallback> resumes;
    QList<HistoryCallback> histories;
};

class MemorySecretStore final : public IPluginSecretStore {
public:
    [[nodiscard]] bool hasSecret(const QString &pluginId, const QString &key) const override {
        return values.contains(pluginId + QLatin1Char('/') + key);
    }
    bool readSecret(const QString &pluginId, const QString &key, QString &value, QString &error) override {
        if (failing) {
            error = QStringLiteral("store-unavailable");
            return false;
        }
        value = values.value(pluginId + QLatin1Char('/') + key);
        return hasSecret(pluginId, key);
    }
    bool writeSecret(const QString &pluginId, const QString &key, const QString &value, QString &error) override {
        if (failing) {
            error = QStringLiteral("store-unavailable");
            return false;
        }
        ++writes;
        values.insert(pluginId + QLatin1Char('/') + key, value);
        return true;
    }
    bool clearSecret(const QString &pluginId, const QString &key, QString &error) override {
        if (failing) {
            error = QStringLiteral("store-unavailable");
            return false;
        }
        values.remove(pluginId + QLatin1Char('/') + key);
        return true;
    }

    QHash<QString, QString> values;
    int writes = 0;
    bool failing = false;
};

inline CrunchyrollLogin LoginFor(const QString &token = QStringLiteral("private-token"),
                                 const QString &profileId = QStringLiteral("private-profile"),
                                 const QString &name = QStringLiteral("Ana")) {
    return {.session = {.token = token, .deviceId = QStringLiteral("private-device")},
            .profile = {.id = profileId, .name = name}};
}

#endif // HAIKENANIME_CRUNCHYROLLTESTSUPPORT_H
