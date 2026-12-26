#include "PlexAuthentication.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QUrlQuery>

#include <utility>

namespace {
const auto PinsUrl = QStringLiteral("https://plex.tv/api/v2/pins");
}

PlexAuthentication::PlexAuthentication(PlexAuthenticationDependencies dependencies)
    : dependencies_(std::move(dependencies)),
      state_(hasToken() ? PluginAccountState::Connected : PluginAccountState::Disconnected) {}

PluginAccountState PlexAuthentication::State() const {
    return loggingIn_ ? PluginAccountState::Connecting : state_;
}

QString PlexAuthentication::SafeMessage() const {
    return loggingIn_ ? tr("Waiting for the login in the browser") : message_;
}

void PlexAuthentication::ConnectAccount() {
    if (!loggingIn_) beginBrowserLogin({});
}

void PlexAuthentication::CancelConnect() {
    cancel();
}

bool PlexAuthentication::DisconnectAccount(QString &error) {
    return disconnect(error);
}

void PlexAuthentication::SetChangedCallback(std::function<void()> callback) {
    changed_ = std::move(callback);
}

void PlexAuthentication::SetSessionCallbacks(std::function<void()> connected, std::function<void()> disconnected) {
    connected_ = std::move(connected);
    disconnected_ = std::move(disconnected);
}

void PlexAuthentication::MarkNeedsLogin() {
    if (state_ == PluginAccountState::Connected) {
        SetState(PluginAccountState::NeedsLogin, tr("Plex no longer accepts this login. Sign in again."));
    }
}

void PlexAuthentication::MarkConnected() {
    // The message of a login that failed meanwhile no longer matters either.
    const bool outdatedMessage = state_ == PluginAccountState::Connected && !message_.isEmpty();
    if (state_ == PluginAccountState::NeedsLogin || outdatedMessage) SetState(PluginAccountState::Connected, {});
}

void PlexAuthentication::SetState(const PluginAccountState state, const QString &message) {
    state_ = state;
    message_ = message;
    NotifyChanged();
}

void PlexAuthentication::NotifyChanged() const {
    if (changed_) changed_();
}

QUrl PlexAuthentication::authUrl(const QString &clientIdentifier, const QString &code, const QString &product) {
    const auto encode = [](const QString &value) { return QString::fromLatin1(QUrl::toPercentEncoding(value)); };
    // Parameters go in the fragment, exactly as documented for app.plex.tv/auth.
    QUrl url(QStringLiteral("https://app.plex.tv/auth"));
    url.setFragment(QStringLiteral("?clientID=%1&code=%2&context%5Bdevice%5D%5Bproduct%5D=%3")
                        .arg(encode(clientIdentifier), encode(code), encode(product)),
                    QUrl::TolerantMode);
    return url;
}

void PlexAuthentication::beginBrowserLogin(std::function<void(const PlexLoginResult &)> completion) {
    if (isLoginInProgress()) finish(PlexLoginStatus::Cancelled, tr("A newer Plex login replaced this one."));
    completion_ = std::move(completion);
    const auto generation = ++generation_;
    loggingIn_ = true;
    NotifyChanged();
    if (dependencies_.http == nullptr || dependencies_.secrets == nullptr) {
        finish(PlexLoginStatus::Failed, tr("Plex integration is not configured."));
        return;
    }
    PlexApiClient api(*dependencies_.http, dependencies_.identity);
    QUrl url(PinsUrl);
    url.setQuery(QUrlQuery{{QStringLiteral("strong"), QStringLiteral("true")}});
    dependencies_.http->send({.method = "POST", .url = url, .headers = api.headers({})},
                             [this, generation](const PlexHttpResponse &response) {
        if (generation != generation_) return;
        const auto pin = QJsonDocument::fromJson(response.body).object();
        const auto id = pin.value(QStringLiteral("id")).toInteger();
        const auto code = pin.value(QStringLiteral("code")).toString();
        if (response.status < 200 || response.status >= 300 || id == 0 || code.isEmpty()) {
            finish(PlexLoginStatus::Failed, tr("Plex login could not be started."));
            return;
        }
        pinId_ = id;
        pinCode_ = code;
        const auto lifetime = pin.value(QStringLiteral("expiresIn")).toInt(DefaultPinLifetimeSeconds);
        expiresAt_ = now().addSecs(lifetime > 0 ? lifetime : DefaultPinLifetimeSeconds);
        const auto url = authUrl(dependencies_.identity.clientIdentifier, code, dependencies_.identity.product);
        if (!dependencies_.openUrl || !dependencies_.openUrl(url)) {
            finish(PlexLoginStatus::Failed, tr("The browser could not be opened for the Plex login."));
            return;
        }
        if (dependencies_.schedule) {
            dependencies_.schedule(PollIntervalMs, [this, generation] {
                if (generation == generation_ && isLoginInProgress()) pollLogin();
            });
        }
    });
}

void PlexAuthentication::pollLogin() {
    if (pinId_ == 0) return;
    const auto generation = generation_;
    PlexApiClient api(*dependencies_.http, dependencies_.identity);
    QUrl url(PinsUrl + QStringLiteral("/%1").arg(pinId_));
    url.setQuery(QUrlQuery{{QStringLiteral("code"), pinCode_}});
    dependencies_.http->send({.url = url, .headers = api.headers({})}, [this, generation](const PlexHttpResponse &response) {
        if (generation != generation_ || !isLoginInProgress()) return;
        if (response.status == 404 || response.status == 410) {
            finish(PlexLoginStatus::TimedOut, tr("The Plex login expired. Try again."));
            return;
        }
        const auto token = QJsonDocument::fromJson(response.body).object().value(QStringLiteral("authToken")).toString();
        if (response.status >= 200 && response.status < 300 && !token.isEmpty()) {
            QString storeError;
            if (!dependencies_.secrets->writeSecret(PluginId, SecretKey, token, storeError)) {
                finish(PlexLoginStatus::Failed, tr("The Plex login could not be stored securely."));
                return;
            }
            finish(PlexLoginStatus::Succeeded, tr("Connected to Plex."));
            return;
        }
        // Not claimed yet, or a transient failure: keep polling until the PIN expires.
        if (now() >= expiresAt_) {
            finish(PlexLoginStatus::TimedOut, tr("The Plex login expired. Try again."));
            return;
        }
        if (dependencies_.schedule) {
            dependencies_.schedule(PollIntervalMs, [this, generation] {
                if (generation == generation_ && isLoginInProgress()) pollLogin();
            });
        }
    });
}

void PlexAuthentication::cancel() {
    if (isLoginInProgress()) finish(PlexLoginStatus::Cancelled, tr("Plex login cancelled."));
}

bool PlexAuthentication::disconnect(QString &error) {
    error.clear();
    QString storeError;
    if (dependencies_.secrets == nullptr || !dependencies_.secrets->clearSecret(PluginId, SecretKey, storeError)) {
        error = tr("The Plex login could not be removed.");
        return false;
    }
    cancel();
    if (disconnected_) disconnected_();
    SetState(PluginAccountState::Disconnected, {});
    return true;
}

bool PlexAuthentication::hasToken() const {
    return dependencies_.secrets != nullptr && dependencies_.secrets->hasSecret(PluginId, SecretKey);
}

bool PlexAuthentication::readToken(QString &token, QString &error) const {
    error.clear();
    QString storeError;
    if (dependencies_.secrets == nullptr || !dependencies_.secrets->readSecret(PluginId, SecretKey, token, storeError)) {
        token.clear();
        error = tr("Not connected to Plex.");
        return false;
    }
    return true;
}

void PlexAuthentication::finish(const PlexLoginStatus status, const QString &message) {
    ++generation_;
    pinId_ = 0;
    pinCode_.clear();
    loggingIn_ = false;
    const bool succeeded = status == PlexLoginStatus::Succeeded;
    // After any other end, the previous login, if there was one, is still the valid one.
    if (succeeded) {
        state_ = PluginAccountState::Connected;
        message_.clear();
        // Before anyone else hears of it: the plugin must forget the previous account first.
        if (connected_) connected_();
        NotifyChanged();
    } else {
        SetState(state_, status == PlexLoginStatus::Cancelled ? QString() : message);
    }
    if (auto completion = std::exchange(completion_, {})) completion({.status = status, .safeMessage = message});
}

QDateTime PlexAuthentication::now() const {
    return dependencies_.clock ? dependencies_.clock() : QDateTime::currentDateTimeUtc();
}
