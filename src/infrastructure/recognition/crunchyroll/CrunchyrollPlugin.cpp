#include "CrunchyrollPlugin.h"

#include <algorithm>
#include <utility>

namespace {
QString NameOf(const CrunchyrollError error) {
    switch (error) {
    case CrunchyrollError::None: return QStringLiteral("none");
    case CrunchyrollError::LoginCancelled: return QStringLiteral("login-cancelled");
    case CrunchyrollError::WebViewUnavailable: return QStringLiteral("webview-unavailable");
    case CrunchyrollError::NotAuthenticated: return QStringLiteral("not-authenticated");
    case CrunchyrollError::Unauthorized: return QStringLiteral("unauthorized");
    case CrunchyrollError::Network: return QStringLiteral("network");
    case CrunchyrollError::RateLimited: return QStringLiteral("rate-limited");
    case CrunchyrollError::Blocked: return QStringLiteral("blocked");
    case CrunchyrollError::InvalidResponse: return QStringLiteral("invalid-response");
    case CrunchyrollError::Internal: return QStringLiteral("internal");
    case CrunchyrollError::BridgeMissing: return QStringLiteral("bridge-missing");
    case CrunchyrollError::BridgeIncompatible: return QStringLiteral("bridge-incompatible");
    case CrunchyrollError::BridgeCrashed: return QStringLiteral("bridge-crashed");
    }
    return {};
}
}

CrunchyrollPlugin::CrunchyrollPlugin(CrunchyrollPluginDependencies dependencies)
    : dependencies_(std::move(dependencies)), tracker_(dependencies_.log) {
    dependencies_.account->SetSessionCallbacks([this] { OnAccountConnected(); }, [this] { OnAccountDisconnected(); });
    dependencies_.account->SetChangedCallback([this] { NotifyStatusChanged(); });
}

QString CrunchyrollPlugin::Id() const {
    return CrunchyrollAccount::PluginId;
}

QString CrunchyrollPlugin::DisplayName() const {
    return QStringLiteral("Crunchyroll");
}

PluginSettingsSchema CrunchyrollPlugin::SettingsSchema() const {
    return {.pluginId = Id(),
            .displayName = DisplayName(),
            .fields = {{.key = PluginEnabledKey,
                        .type = PluginSettingType::Boolean,
                        .label = tr("Recognize episodes watched on Crunchyroll"),
                        .description = tr("Observes the connected profile while HaikenAnime is open."),
                        .defaultValue = true},
                       {.key = QStringLiteral("pollSeconds"),
                        .type = PluginSettingType::Number,
                        .label = tr("Polling interval (seconds)"),
                        .defaultValue = DefaultPollSeconds,
                        .minimum = MinimumPollSeconds,
                        .maximum = MaximumPollSeconds}}};
}

void CrunchyrollPlugin::ApplySettings(const QVariantMap &values) {
    SetPollInterval(values.value(QStringLiteral("pollSeconds"), DefaultPollSeconds).toInt());
}

bool CrunchyrollPlugin::IsEnabled() const {
    return enabled_;
}

PluginStatus CrunchyrollPlugin::Status() const {
    const auto &account = *dependencies_.account;
    switch (account.State()) {
    case PluginAccountState::Disconnected:
        return {PluginStatusKind::ActionNeeded, tr("Connect your account")};
    case PluginAccountState::Connecting:
        return {PluginStatusKind::Connecting, account.SafeMessage()};
    case PluginAccountState::Connected:
        return {PluginStatusKind::Ready, account.DisplayName().isEmpty()
                                             ? tr("Connected")
                                             : tr("Connected as %1").arg(account.DisplayName())};
    case PluginAccountState::NeedsLogin:
        return {PluginStatusKind::ActionNeeded, tr("Sign in again")};
    case PluginAccountState::Unavailable:
        break;
    }
    return {PluginStatusKind::Unavailable, account.SafeMessage()};
}

void CrunchyrollPlugin::SetStatusChangedCallback(std::function<void()> callback) {
    statusChanged_ = std::move(callback);
}

IPluginAccount *CrunchyrollPlugin::Account() {
    return dependencies_.account;
}

void CrunchyrollPlugin::NotifyStatusChanged() const {
    if (statusChanged_) statusChanged_();
}

void CrunchyrollPlugin::Observe(IPlaybackObserver &observer) {
    observer_ = &observer;
    Start();
}

void CrunchyrollPlugin::Stop() {
    if (observer_ == nullptr) return;
    Halt(StopReason::Closed);
    observer_ = nullptr;
    resumed_ = false;
    dependencies_.bridge->shutdown();
    InterruptTest();
}

void CrunchyrollPlugin::SetEnabled(const bool enabled) {
    const bool changed = std::exchange(enabled_, enabled) != enabled;
    LogState();
    if (changed) NotifyStatusChanged();
    if (!enabled_) {
        if (activity_ == Activity::Idle && !resumed_) return;
        Halt(StopReason::Closed);
        tracker_.Reset();
        InterruptTest();
        EndBridge();
    } else if (activity_ == Activity::Requesting) {
        ResetFailures();
        crashes_.clear();
    } else {
        Start();
    }
}

void CrunchyrollPlugin::SetPollInterval(const int seconds) {
    pollSeconds_ = qBound(MinimumPollSeconds, seconds, MaximumPollSeconds);
}

void CrunchyrollPlugin::TestConnection(std::function<void(const ConnectionTestResult &)> completion) {
    if (!dependencies_.account->hasSavedSession()) {
        completion({.succeeded = false, .safeMessage = tr("Connect your Crunchyroll account first.")});
        return;
    }
    const auto test = ++test_;
    // Only one test runs at a time, but every caller gets an answer.
    if (const auto previous = std::exchange(testCompletion_, std::move(completion))) previous(InterruptedTest());
    // The answer is only checked: applying it would move the reference between two polls.
    const auto checkHistory = [this, test] {
        dependencies_.bridge->history([this, test](const CrunchyrollError error, const CrunchyrollHistory &history) {
            if (test != test_ || !testCompletion_) return;
            if (error != CrunchyrollError::None) {
                FinishTest(test, {.succeeded = false, .safeMessage = CrunchyrollAccount::MessageFor(error)});
                return;
            }
            if (history.session) dependencies_.account->UpdateSession(*history.session);
            FinishTest(test, {.succeeded = true,
                              .safeMessage = tr("Connected to Crunchyroll as %1.")
                                                 .arg(dependencies_.account->DisplayName())});
            if (enabled_ && activity_ == Activity::Idle) Start();
        });
    };
    if (resumed_) {
        checkHistory();
        return;
    }
    dependencies_.account->Resume([this, test, checkHistory](const CrunchyrollError error) {
        if (test != test_ || !testCompletion_) return;
        if (error == CrunchyrollError::None) {
            checkHistory();
        } else {
            FinishTest(test, {.succeeded = false, .safeMessage = CrunchyrollAccount::MessageFor(error)});
        }
    });
}

void CrunchyrollPlugin::FinishTest(const quint64 test, const ConnectionTestResult &result) {
    if (test != test_ || !testCompletion_) return;
    std::exchange(testCompletion_, {})(result);
    // A disabled plugin runs the bridge only for the test.
    if (!enabled_ && observer_ != nullptr) EndBridge();
}

void CrunchyrollPlugin::InterruptTest() {
    FinishTest(test_, InterruptedTest());
}

ConnectionTestResult CrunchyrollPlugin::InterruptedTest() {
    return {.succeeded = false, .safeMessage = tr("The connection test was interrupted.")};
}

void CrunchyrollPlugin::Start() {
    if (!enabled_ || observer_ == nullptr || !dependencies_.account->hasSavedSession()) return;
    ++generation_;
    ResetFailures();
    crashes_.clear();
    if (resumed_) {
        Poll();
    } else {
        Resume();
    }
}

void CrunchyrollPlugin::Halt(const StopReason reason) {
    ++generation_;
    activity_ = Activity::Idle;
    EndSession(reason);
}

void CrunchyrollPlugin::Resume() {
    activity_ = Activity::Requesting;
    dependencies_.account->Resume([this, generation = generation_](const CrunchyrollError error) {
        if (generation != generation_) return;
        if (error == CrunchyrollError::None) {
            resumed_ = true;
            Log(QStringLiteral("Crunchyroll login accepted"));
            Poll();
        } else if (error == CrunchyrollError::NotAuthenticated) {
            // The account already asks for a new login.
            Log(QStringLiteral("Crunchyroll login refused: other-profile"));
            Halt(StopReason::Unavailable);
        } else {
            OnFailure(error);
        }
    });
}

void CrunchyrollPlugin::Poll() {
    activity_ = Activity::Requesting;
    dependencies_.bridge->history([this, generation = generation_](const CrunchyrollError error,
                                                                   const CrunchyrollHistory &history) {
        if (generation == generation_) OnHistory(error, history);
    });
}

void CrunchyrollPlugin::OnHistory(const CrunchyrollError error, const CrunchyrollHistory &history) {
    if (error != CrunchyrollError::None) {
        OnFailure(error);
        return;
    }
    if (history.session) dependencies_.account->UpdateSession(*history.session);
    if (history.items.isEmpty() && hadItems_) {
        OnFailure(CrunchyrollError::InvalidResponse);
        return;
    }
    hadItems_ = !history.items.isEmpty();
    ResetFailures();
    if (dependencies_.account->State() == PluginAccountState::Unavailable) dependencies_.account->MarkConnected();
    ScheduleNext(pollSeconds_);
    LogHistory(history.items);
    tracker_.Apply(history.items, Now(), *observer_);
}

void CrunchyrollPlugin::OnFailure(const CrunchyrollError error) {
    HandleFailure(error);
    Log(QStringLiteral("Crunchyroll request failed: %1 next=%2")
            .arg(NameOf(error), activity_ == Activity::Waiting ? QStringLiteral("%1s").arg(nextDelaySeconds_)
                                                               : QStringLiteral("none")));
}

void CrunchyrollPlugin::HandleFailure(const CrunchyrollError error) {
    switch (error) {
    case CrunchyrollError::RateLimited:
        Suspend(error, RateLimitSeconds);
        return;
    case CrunchyrollError::Blocked:
        Suspend(error, BlockedSeconds);
        return;
    case CrunchyrollError::BridgeMissing:
    case CrunchyrollError::BridgeIncompatible:
        resumed_ = false;
        Suspend(error, 0);
        return;
    case CrunchyrollError::Unauthorized:
        resumed_ = false;
        if (!std::exchange(unauthorizedRetried_, true)) {
            ScheduleNext(UnauthorizedRetrySeconds);
            return;
        }
        Halt(StopReason::Unavailable);
        dependencies_.account->MarkNeedsLogin();
        return;
    case CrunchyrollError::InvalidResponse:
        if (++invalidAnswers_ >= FailuresBeforeSessionEnds) {
            Suspend(error, ChangedFormatSeconds);
        } else {
            ScheduleNext(pollSeconds_);
        }
        return;
    case CrunchyrollError::NotAuthenticated:
        // The bridge ended between two requests, and the new process does not know the login.
    case CrunchyrollError::BridgeCrashed: {
        resumed_ = false;
        crashes_.removeIf([now = Now()](const QDateTime &crash) { return crash.secsTo(now) > CrashWindowSeconds; });
        crashes_.append(Now());
        constexpr int delays[] = {5, 30, 120};
        if (crashes_.size() > std::ssize(delays)) {
            Suspend(CrunchyrollError::BridgeCrashed, 0);
        } else {
            ScheduleNext(delays[crashes_.size() - 1]);
        }
        return;
    }
    default: {
        ++networkFailures_;
        int delay = pollSeconds_;
        for (int failure = 0; failure < networkFailures_ && delay < MaximumBackoffSeconds; ++failure) delay *= 2;
        delay = std::min(delay, MaximumBackoffSeconds);
        if (networkFailures_ >= FailuresBeforeSessionEnds) {
            Suspend(error, delay);
        } else {
            ScheduleNext(delay);
        }
    }
    }
}

void CrunchyrollPlugin::Suspend(const CrunchyrollError error, const int delaySeconds) {
    Halt(StopReason::Unavailable);
    dependencies_.account->MarkUnavailable(CrunchyrollAccount::MessageFor(error));
    if (delaySeconds > 0) ScheduleNext(delaySeconds);
}

void CrunchyrollPlugin::ScheduleNext(const int delaySeconds) {
    activity_ = Activity::Waiting;
    nextDelaySeconds_ = delaySeconds;
    dependencies_.schedule(delaySeconds * 1000, [this, generation = generation_] {
        if (generation != generation_) return;
        if (resumed_) {
            Poll();
        } else {
            Resume();
        }
    });
}

void CrunchyrollPlugin::OnAccountConnected() {
    // The previous login may belong to another profile.
    OnAccountDisconnected();
    if (enabled_) {
        Start();
    } else {
        EndBridge();
    }
}

void CrunchyrollPlugin::OnAccountDisconnected() {
    Halt(StopReason::Closed);
    tracker_.Reset();
    hadItems_ = false;
    resumed_ = false;
    InterruptTest();
}

void CrunchyrollPlugin::EndBridge() {
    resumed_ = false;
    // The login window belongs to the same process.
    if (dependencies_.account->State() != PluginAccountState::Connecting) dependencies_.bridge->shutdown();
}

void CrunchyrollPlugin::ResetFailures() {
    networkFailures_ = 0;
    invalidAnswers_ = 0;
    unauthorizedRetried_ = false;
}

void CrunchyrollPlugin::EndSession(const StopReason reason) {
    if (observer_ != nullptr) tracker_.Stop(reason, *observer_);
}

void CrunchyrollPlugin::Log(const QString &message) const {
    if (dependencies_.log) dependencies_.log(message);
}

void CrunchyrollPlugin::LogState() {
    const auto state = !enabled_
        ? QStringLiteral("Crunchyroll recognition disabled")
        : QStringLiteral("Crunchyroll recognition enabled: account=%1 poll=%2s")
              .arg(dependencies_.account->hasSavedSession() ? QStringLiteral("connected") : QStringLiteral("none"))
              .arg(pollSeconds_);
    if (std::exchange(loggedState_, state) != state) Log(state);
}

void CrunchyrollPlugin::LogHistory(const QList<CrunchyrollHistoryItem> &items) {
    const auto latest = std::ranges::max_element(items, {}, &CrunchyrollHistoryItem::datePlayed);
    const auto summary = latest == items.cend()
        ? QStringLiteral("Crunchyroll history: items=0")
        : QStringLiteral("Crunchyroll history: items=%1 latest=%2 episode=%3 position=%4s")
              .arg(items.size()).arg(latest->contentId)
              .arg(latest->episodeNumber ? QString::number(*latest->episodeNumber) : QStringLiteral("none"))
              .arg(latest->playheadSeconds);
    if (std::exchange(loggedHistory_, summary) == summary) return;
    // The age shows whether the site is updating the item; it is not part of the comparison.
    Log(latest == items.cend() ? summary
                               : summary + QStringLiteral(" played=%1s ago").arg(latest->datePlayed.secsTo(Now())));
}

QDateTime CrunchyrollPlugin::Now() const {
    return dependencies_.clock ? dependencies_.clock() : QDateTime::currentDateTimeUtc();
}
