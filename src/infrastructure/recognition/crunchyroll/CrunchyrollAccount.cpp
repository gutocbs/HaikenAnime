#include "CrunchyrollAccount.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

namespace {
QString Translate(const char *text) {
    return QCoreApplication::translate("CrunchyrollAccount", text);
}

QString Serialize(const CrunchyrollLogin &login) {
    const QJsonObject object{{QStringLiteral("token"), login.session.token},
                             {QStringLiteral("deviceId"), login.session.deviceId},
                             {QStringLiteral("profileId"), login.profile.id},
                             {QStringLiteral("profileName"), login.profile.name}};
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

std::optional<CrunchyrollLogin> Deserialize(const QString &secret) {
    const auto object = QJsonDocument::fromJson(secret.toUtf8()).object();
    CrunchyrollLogin login{.session = {.token = object[QStringLiteral("token")].toString(),
                                       .deviceId = object[QStringLiteral("deviceId")].toString()},
                           .profile = {.id = object[QStringLiteral("profileId")].toString(),
                                       .name = object[QStringLiteral("profileName")].toString()}};
    if (login.session.token.isEmpty() || login.session.deviceId.isEmpty() || login.profile.id.isEmpty()) {
        return std::nullopt;
    }
    return login;
}
}

CrunchyrollAccount::CrunchyrollAccount(ICrunchyrollBridge &bridge, IPluginSecretStore &secrets)
    : bridge_(bridge), secrets_(secrets) {
    if (!secrets_.hasSecret(PluginId, SecretKey)) return;
    QString secret;
    QString error;
    if (secrets_.readSecret(PluginId, SecretKey, secret, error)) saved_ = Deserialize(secret);
    if (saved_) {
        state_ = PluginAccountState::Connected;
    } else {
        MarkNeedsLogin();
    }
}

QString CrunchyrollAccount::MessageFor(const CrunchyrollError error) {
    switch (error) {
    case CrunchyrollError::None:
    case CrunchyrollError::LoginCancelled:
        return {};
    case CrunchyrollError::NotAuthenticated:
    case CrunchyrollError::Unauthorized:
        return Translate("Sign in to Crunchyroll again.");
    case CrunchyrollError::Network:
        return Translate("Crunchyroll could not be reached.");
    case CrunchyrollError::RateLimited:
        return Translate("Crunchyroll asked to wait before trying again.");
    case CrunchyrollError::Blocked:
        return Translate("Crunchyroll blocked the connection.");
    case CrunchyrollError::InvalidResponse:
        return Translate("Crunchyroll changed its answers. HaikenAnime needs an update.");
    case CrunchyrollError::WebViewUnavailable:
        return Translate("Microsoft Edge WebView2 is required to sign in.");
    case CrunchyrollError::BridgeMissing:
        return Translate("The Crunchyroll component is not installed.");
    case CrunchyrollError::BridgeIncompatible:
        return Translate("The Crunchyroll component does not match this version of HaikenAnime.");
    case CrunchyrollError::Internal:
    case CrunchyrollError::BridgeCrashed:
        return Translate("The Crunchyroll component stopped working.");
    }
    return {};
}

PluginAccountState CrunchyrollAccount::state() const {
    return connecting_ ? PluginAccountState::Connecting : state_;
}

QString CrunchyrollAccount::displayName() const {
    return saved_ ? saved_->profile.name : QString();
}

QString CrunchyrollAccount::safeMessage() const {
    return connecting_ ? Translate("Choose the profile in the Crunchyroll window, then close it.") : message_;
}

void CrunchyrollAccount::connectAccount() {
    if (connecting_) return;
    connecting_ = true;
    NotifyChanged();
    bridge_.login([this, generation = generation_](const CrunchyrollError error, const CrunchyrollLogin &login) {
        if (generation == generation_) OnLogin(error, login);
    });
}

void CrunchyrollAccount::cancelConnect() {
    if (connecting_) bridge_.cancelLogin();
}

bool CrunchyrollAccount::disconnectAccount(QString &error) {
    if (!secrets_.clearSecret(PluginId, SecretKey, error)) return false;
    ++generation_;
    saved_.reset();
    connecting_ = false;
    // Also closes a login window that is still open.
    bridge_.shutdown();
    if (disconnected_) disconnected_();
    SetState(PluginAccountState::Disconnected, {});
    return true;
}

void CrunchyrollAccount::setChangedCallback(std::function<void()> callback) {
    changed_ = std::move(callback);
}

void CrunchyrollAccount::SetSessionCallbacks(std::function<void()> connected, std::function<void()> disconnected) {
    connected_ = std::move(connected);
    disconnected_ = std::move(disconnected);
}

void CrunchyrollAccount::OnLogin(const CrunchyrollError error, const CrunchyrollLogin &login) {
    connecting_ = false;
    if (error != CrunchyrollError::None) {
        // The previous login, if any, is still valid.
        SetState(state_, MessageFor(error));
        return;
    }
    const bool stored = Store(login);
    if (stored) {
        ++generation_;
        SetState(PluginAccountState::Connected, {});
    } else {
        // The bridge already uses the login that could not be kept.
        bridge_.shutdown();
        SetState(state_, Translate("The Crunchyroll login could not be saved."));
    }
    if ((stored || saved_) && connected_) connected_();
}

void CrunchyrollAccount::Resume(std::function<void(CrunchyrollError)> completion) {
    if (!saved_) {
        completion(CrunchyrollError::NotAuthenticated);
        return;
    }
    bridge_.resume(saved_->session, [this, generation = generation_, completion = std::move(completion)](
                                        const CrunchyrollError error, const CrunchyrollLogin &login) {
        if (generation != generation_) return;
        if (error != CrunchyrollError::None) {
            completion(error);
        } else if (login.profile.id != saved_->profile.id) {
            MarkNeedsLogin();
            completion(CrunchyrollError::NotAuthenticated);
        } else {
            if (login.session != saved_->session || login.profile.name != saved_->profile.name) Store(login);
            MarkConnected();
            completion(CrunchyrollError::None);
        }
    });
}

void CrunchyrollAccount::UpdateSession(const CrunchyrollSession &session) {
    if (!saved_ || session == saved_->session) return;
    // Even when it cannot be stored, the current token is the one that works until the application closes.
    if (!Store({.session = session, .profile = saved_->profile})) saved_->session = session;
}

void CrunchyrollAccount::MarkConnected() {
    SetState(PluginAccountState::Connected, {});
}

void CrunchyrollAccount::MarkNeedsLogin() {
    SetState(PluginAccountState::NeedsLogin, MessageFor(CrunchyrollError::Unauthorized));
}

void CrunchyrollAccount::MarkUnavailable(const QString &safeMessage) {
    SetState(PluginAccountState::Unavailable, safeMessage);
}

bool CrunchyrollAccount::Store(const CrunchyrollLogin &login) {
    QString error;
    if (!secrets_.writeSecret(PluginId, SecretKey, Serialize(login), error)) return false;
    saved_ = login;
    return true;
}

void CrunchyrollAccount::SetState(const PluginAccountState state, const QString &message) {
    state_ = state;
    message_ = message;
    NotifyChanged();
}

void CrunchyrollAccount::NotifyChanged() const {
    if (changed_) changed_();
}
