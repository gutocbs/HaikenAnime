#ifndef HAIKENANIME_CRUNCHYROLLACCOUNT_H
#define HAIKENANIME_CRUNCHYROLLACCOUNT_H

#include <QCoreApplication>
#include <QString>

#include <functional>
#include <optional>

#include "../../../application/recognition/IPluginAccount.h"
#include "../../../application/recognition/IPluginSecretStore.h"
#include "ICrunchyrollBridge.h"

/// Crunchyroll login and its single stored secret. The token never leaves here except to the bridge.
class CrunchyrollAccount final : public IPluginAccount {
    Q_DECLARE_TR_FUNCTIONS(CrunchyrollAccount)

public:
    static inline const QString PluginId = QStringLiteral("crunchyroll");
    static inline const QString SecretKey = QStringLiteral("session");

    /// `warning` receives why the stored login could not be read or saved, never its content; optional.
    CrunchyrollAccount(ICrunchyrollBridge &bridge, IPluginSecretStore &secrets,
                       std::function<void(const QString &)> warning = {});

    [[nodiscard]] static QString MessageFor(CrunchyrollError error);

    [[nodiscard]] PluginAccountState State() const override;
    [[nodiscard]] QString DisplayName() const override;
    [[nodiscard]] QString SafeMessage() const override;
    void ConnectAccount() override;
    void CancelConnect() override;
    bool DisconnectAccount(QString &error) override;
    void SetChangedCallback(std::function<void()> callback) override;

    [[nodiscard]] bool hasSavedSession() const { return saved_.has_value(); }
    /// Restores the saved login in the bridge. Completes with NotAuthenticated when only a new login
    /// can help. Does not complete when the login is replaced or removed meanwhile.
    void Resume(std::function<void(CrunchyrollError)> completion);
    /// Stores a token renewed by Crunchyroll. Ignored after a disconnection.
    void UpdateSession(const CrunchyrollSession &session);
    void MarkConnected();
    void MarkNeedsLogin();
    void MarkUnavailable(const QString &safeMessage);
    /// connected: another login was stored. disconnected: the login was removed and the bridge ended.
    void SetSessionCallbacks(std::function<void()> connected, std::function<void()> disconnected);

private:
    void OnLogin(CrunchyrollError error, const CrunchyrollLogin &login);
    bool Store(const CrunchyrollLogin &login);
    void SetState(PluginAccountState state, const QString &message);
    void NotifyChanged() const;
    void Warn(const QString &message) const;

    ICrunchyrollBridge &bridge_;
    IPluginSecretStore &secrets_;
    std::function<void(const QString &)> warning_;
    std::function<void()> changed_;
    std::function<void()> connected_;
    std::function<void()> disconnected_;
    std::optional<CrunchyrollLogin> saved_;
    PluginAccountState state_ = PluginAccountState::Disconnected;
    QString message_;
    /// A login in progress does not change the state of the login it may replace.
    bool connecting_ = false;
    /// Changes with every stored or removed login, so late answers about the old one are ignored.
    quint64 generation_ = 0;
};

#endif // HAIKENANIME_CRUNCHYROLLACCOUNT_H
