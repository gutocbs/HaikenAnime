#include "PlexPlugin.h"

#include <algorithm>
#include <utility>

namespace {
const auto PluginId = QStringLiteral("plex");

bool IsMovie(const PlexSession &session) {
    return session.type == QStringLiteral("movie");
}

bool IsVideo(const PlexSession &session) {
    return IsMovie(session) || session.type == QStringLiteral("episode");
}

/// Same user, device and episode: two session keys for it mean the older one was closed.
/// Without a number, the title tells two movies or specials apart.
QString PlaybackKey(const PlexSession &session) {
    return QStringList{session.userId, session.playerId, session.showTitle,
                       QString::number(session.season.value_or(-1)), QString::number(session.episode.value_or(-1)),
                       session.episode ? QString() : session.episodeTitle}
        .join(QLatin1Char('|'));
}

std::optional<EpisodeCandidate> CandidateFor(const PlexSession &session) {
    EpisodeCandidateData data{.confidence = PlexPlugin::StructuredMetadataConfidence};
    if (IsMovie(session)) {
        data.title = session.episodeTitle;
        data.specificTitles = {session.originalTitle};
        data.isMovie = true;
        return EpisodeCandidate::create(std::move(data));
    }
    data.title = session.showTitle;
    data.season = session.season;
    if (session.episode.value_or(0) >= 1) data.episode = session.episode;
    // Season 0 holds the specials; they may have their own entry on AniList.
    if (!data.episode || data.season == 0) {
        data.specificTitles = {session.episodeTitle};
        if (session.episode) data.specialLabel = QString::number(*session.episode);
    }
    return EpisodeCandidate::create(std::move(data));
}

EpisodeDetails DetailsOf(const PlexSession &session) {
    return {.sourceTitle = IsMovie(session) ? session.episodeTitle : session.showTitle,
            .title = session.episodeTitle,
            .summary = session.summary,
            .durationSeconds = session.durationMs > 0 ? std::optional<int>(static_cast<int>(session.durationMs / 1000))
                                                      : std::nullopt,
            .airDate = session.airDate};
}

QSet<QString> SplitUsers(const QString &value) {
    QSet<QString> users;
    for (const auto &user : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (!user.trimmed().isEmpty()) users.insert(user.trimmed());
    }
    return users;
}

PlaybackState StateOf(const QString &plexState) {
    // Buffering is not watching: only "playing" accumulates time.
    return plexState == QStringLiteral("playing") ? PlaybackState::Playing : PlaybackState::Paused;
}
}

PlexPlugin::PlexPlugin(PlexPluginDependencies dependencies) : dependencies_(std::move(dependencies)) {
    if (dependencies_.authentication == nullptr) return;
    dependencies_.authentication->SetSessionCallbacks([this] { OnAccountConnected(); },
                                                      [this] { OnAccountDisconnected(); });
    // Always passed on: the account page also shows the message, which is not part of the status.
    dependencies_.authentication->SetChangedCallback([this] {
        reportedStatus_ = Status();
        if (statusChanged_) statusChanged_();
    });
}

QString PlexPlugin::Id() const {
    return PluginId;
}

QString PlexPlugin::DisplayName() const {
    return QStringLiteral("Plex");
}

PluginSettingsSchema PlexPlugin::SettingsSchema() const {
    return {.pluginId = PluginId,
            .displayName = DisplayName(),
            .fields = {{.key = PluginEnabledKey,
                        .type = PluginSettingType::Boolean,
                        .label = tr("Recognize episodes watched on Plex"),
                        .description = tr("Observes the chosen server while HaikenAnime is open."),
                        .defaultValue = true},
                       {.key = QStringLiteral("serverId"),
                        .type = PluginSettingType::RemoteSelection,
                        .label = tr("Server"),
                        .description = tr("Plex Media Server whose sessions are observed.")},
                       {.key = QStringLiteral("selectedUsers"),
                        .type = PluginSettingType::RemoteMultiSelection,
                        .label = tr("Observed users"),
                        .description = tr("Plex accounts whose playback updates this profile."),
                        .dependsOn = QStringLiteral("serverId")},
                       {.key = QStringLiteral("pollSeconds"),
                        .type = PluginSettingType::Number,
                        .label = tr("Polling interval (seconds)"),
                        .defaultValue = DefaultPollSeconds,
                        .minimum = 5,
                        .maximum = MaximumPollSeconds}}};
}

void PlexPlugin::ApplySettings(const QVariantMap &values) {
    setPollInterval(values.value(QStringLiteral("pollSeconds"), DefaultPollSeconds).toInt());
    setSelectedUsers(SplitUsers(values.value(QStringLiteral("selectedUsers")).toString()));
    const auto serverId = values.value(QStringLiteral("serverId")).toString();
    if (serverId != wantedServerId_) ForgetServer();
    wantedServerId_ = serverId;
    NotifyIfChanged();
}

void PlexPlugin::SetEnabled(const bool enabled) {
    const bool changed = std::exchange(enabled_, enabled) != enabled;
    if (enabled) {
        Start();
    } else if (changed) {
        ++generation_;
        stopAll(StopReason::Closed);
        answered_ = false;
        lastError_.clear();
    }
    if (changed) {
        reportedStatus_ = Status();
        if (statusChanged_) statusChanged_();
    }
}

PluginStatus PlexPlugin::Status() const {
    const auto account = dependencies_.authentication ? dependencies_.authentication->State()
                                                      : PluginAccountState::Disconnected;
    if (account == PluginAccountState::Connecting) {
        return {PluginStatusKind::Connecting, dependencies_.authentication->SafeMessage()};
    }
    if (account == PluginAccountState::Disconnected) {
        return {PluginStatusKind::ActionNeeded, tr("Connect your account")};
    }
    if (account == PluginAccountState::NeedsLogin) return {PluginStatusKind::ActionNeeded, tr("Sign in again")};
    if (wantedServerId_.isEmpty()) return {PluginStatusKind::ActionNeeded, tr("Choose a server")};
    if (selectedUsers_.isEmpty()) return {PluginStatusKind::ActionNeeded, tr("Choose the users")};
    if (!lastError_.isEmpty()) return {PluginStatusKind::Unavailable, lastError_};
    if (!answered_ || !server_) return {PluginStatusKind::Connecting, tr("Connecting")};
    return {PluginStatusKind::Ready, tr("Connected · %1").arg(server_->name)};
}

void PlexPlugin::SetStatusChangedCallback(std::function<void()> callback) {
    statusChanged_ = std::move(callback);
}

void PlexPlugin::NotifyIfChanged() {
    auto status = Status();
    if (std::exchange(reportedStatus_, status) != status && statusChanged_) statusChanged_();
}

void PlexPlugin::Start() {
    const auto generation = ++generation_;
    consecutiveFailures_ = 0;
    if (wantedServerId_.isEmpty() || dependencies_.authentication == nullptr
        || !dependencies_.authentication->hasToken()) {
        if (polling_) pollSessions();
        return;
    }
    selectServer(wantedServerId_, [this, generation](const bool selected, const QString &message) {
        if (!selected && !message.isEmpty() && dependencies_.warning) dependencies_.warning(message);
        if (generation != generation_) return;
        // A server that is already known may answer even while plex.tv does not.
        if (!server_) lastError_ = message;
        if (polling_) {
            if (server_) {
                pollSessions();
            } else {
                scheduleNextPoll(generation);
            }
        }
        NotifyIfChanged();
    });
}

void PlexPlugin::OnAccountConnected() {
    // The new account may not see the previous server, and its token must not be used again.
    OnAccountDisconnected();
    if (enabled_) Start();
}

void PlexPlugin::OnAccountDisconnected() {
    ++account_;
    ++generation_;
    listedServers_.clear();
    ForgetServer();
}

void PlexPlugin::ForgetServer() {
    stopAll(StopReason::Closed);
    server_.reset();
    answered_ = false;
    lastError_.clear();
}

void PlexPlugin::MarkAccount(const PlexApiError result) {
    if (result == PlexApiError::Unauthorized) dependencies_.authentication->MarkNeedsLogin();
    if (result == PlexApiError::None) dependencies_.authentication->MarkConnected();
}

void PlexPlugin::LoadOptions(const QString &key, const QVariantMap &values,
                             std::function<void(const PluginOptionsResult &)> completion) {
    if (key == QStringLiteral("serverId")) {
        DiscoverServers([this, completion = std::move(completion)](const QString &failure) {
            PluginOptionsResult result{.succeeded = failure.isEmpty(), .safeMessage = failure};
            if (result.succeeded) {
                for (const auto &server : listedServers_) result.options.append({server.clientIdentifier, server.name});
            }
            completion(result);
        });
        return;
    }
    if (key != QStringLiteral("selectedUsers")) {
        completion({.safeMessage = tr("This setting has no options to load.")});
        return;
    }
    const auto serverId = values.value(QStringLiteral("serverId")).toString();
    if (serverId.isEmpty()) {
        completion({.safeMessage = tr("Choose a server first.")});
        return;
    }
    const auto listed = [this, serverId] {
        const auto found = std::ranges::find(listedServers_, serverId, &PlexServer::clientIdentifier);
        return found == listedServers_.end() ? std::nullopt : std::optional<PlexServer>(*found);
    };
    if (const auto server = listed()) {
        LoadUsers(*server, std::move(completion));
        return;
    }
    DiscoverServers([this, listed, completion = std::move(completion)](const QString &failure) {
        const auto server = failure.isEmpty() ? listed() : std::nullopt;
        if (server) {
            LoadUsers(*server, completion);
        } else {
            completion({.safeMessage = failure.isEmpty() ? tr("The selected Plex server is no longer available.")
                                                         : failure});
        }
    });
}

void PlexPlugin::DiscoverServers(std::function<void(const QString &)> completion) {
    QString token;
    QString error;
    if (dependencies_.authentication == nullptr || dependencies_.api == nullptr
        || !dependencies_.authentication->readToken(token, error)) {
        completion(tr("Connect your Plex account first."));
        return;
    }
    if (discovery_ && discovery_->account == account_) {
        discovery_->waiting.append(std::move(completion));
        return;
    }
    const auto discovery = std::make_shared<Discovery>(Discovery{.account = account_, .waiting = {std::move(completion)}});
    discovery_ = discovery;
    dependencies_.api->discoverServers(token, [this, discovery](const PlexApiError result,
                                                                const QList<PlexServer> &servers) {
        QString failure;
        if (discovery->account == account_) {
            MarkAccount(result);
            if (result == PlexApiError::None) {
                listedServers_ = servers;
            } else {
                failure = result == PlexApiError::Unauthorized ? tr("The Plex login is no longer valid.")
                                                               : tr("plex.tv could not be reached.");
            }
        }
        if (discovery_ == discovery) discovery_.reset();
        for (const auto &waiting : std::exchange(discovery->waiting, {})) {
            // Checked for each one: the previous one may have changed the account.
            waiting(discovery->account == account_ ? failure : tr("The Plex account changed. Try again."));
        }
    });
}

void PlexPlugin::LoadUsers(const PlexServer &server, std::function<void(const PluginOptionsResult &)> completion) {
    dependencies_.api->listUsers(server, [this, account = account_, serverId = server.clientIdentifier,
                                           completion = std::move(completion)](
                                             const PlexApiError result, const QList<PlexAccount> &accounts) {
        if (account != account_) {
            completion({.safeMessage = tr("The Plex account changed. Try again.")});
            return;
        }
        if (result != PlexApiError::None) {
            // Its token or address may have changed: the next attempt asks plex.tv again.
            listedServers_.removeIf([&serverId](const PlexServer &listed) { return listed.clientIdentifier == serverId; });
            completion({.safeMessage = tr("Plex users could not be listed.")});
            return;
        }
        PluginOptionsResult options{.succeeded = true};
        for (const auto &user : accounts) options.options.append({user.id, user.name});
        completion(options);
    });
}

void PlexPlugin::Observe(IPlaybackObserver &observer) {
    observer_ = &observer;
    polling_ = true;
    ++generation_;
    pollSessions();
}

void PlexPlugin::TestConnection(std::function<void(const ConnectionTestResult &)> completion) {
    DiscoverServers([this, completion = std::move(completion)](const QString &failure) {
        if (!failure.isEmpty()) {
            completion({.succeeded = false, .safeMessage = failure});
        } else if (listedServers_.isEmpty()) {
            completion({.succeeded = false, .safeMessage = tr("No Plex Media Server is available to this account.")});
        } else {
            completion({.succeeded = true, .safeMessage = tr("Connected to Plex.")});
        }
    });
}

void PlexPlugin::Stop() {
    polling_ = false;
    ++generation_;
    stopAll(StopReason::Closed);
}

void PlexPlugin::setServer(const PlexServer &server) {
    if (server_.has_value() && server_->clientIdentifier != server.clientIdentifier) ForgetServer();
    server_ = server;
    wantedServerId_ = server.clientIdentifier;
}

void PlexPlugin::selectServer(const QString &serverId, std::function<void(bool, const QString &)> completion) {
    // Remembered even if this attempt fails, so later polls keep trying (e.g. network not up at boot).
    wantedServerId_ = serverId;
    QString token;
    QString error;
    if (dependencies_.authentication == nullptr || dependencies_.api == nullptr
        || !dependencies_.authentication->readToken(token, error)) {
        LogSelectionFailure(serverId, QStringLiteral("not-connected"));
        completion(false, tr("Connect your Plex account first."));
        return;
    }
    dependencies_.api->discoverServers(token, [this, serverId, account = account_, completion = std::move(completion)](
                                                  const PlexApiError result, const QList<PlexServer> &servers) {
        if (account != account_ || serverId != wantedServerId_) {
            // Another account or server was chosen meanwhile; there is nothing to explain to anyone.
            completion(false, {});
            return;
        }
        MarkAccount(result);
        if (result != PlexApiError::None) {
            LogSelectionFailure(serverId, result == PlexApiError::Unauthorized ? QStringLiteral("unauthorized")
                                                                               : QStringLiteral("plex-tv-unavailable"));
            completion(false, tr("Plex servers could not be listed."));
            return;
        }
        for (const auto &server : servers) {
            if (server.clientIdentifier == serverId) {
                setServer(server);
                lastSelectionFailure_.clear();
                completion(true, {});
                return;
            }
        }
        LogSelectionFailure(serverId, QStringLiteral("not-found"));
        completion(false, tr("The selected Plex server is no longer available."));
    });
}

void PlexPlugin::setSelectedUsers(const QSet<QString> &userIds) {
    selectedUsers_ = userIds;
}

void PlexPlugin::setPollInterval(const int seconds) {
    // Observation counts at most 60 s between two snapshots, so slower polling would undercount playback.
    pollSeconds_ = qBound(5, seconds, MaximumPollSeconds);
}

void PlexPlugin::pollSessions() {
    if (!enabled_) return;
    const auto generation = generation_;
    if (selectedUsers_.isEmpty() || dependencies_.api == nullptr || (!server_ && wantedServerId_.isEmpty())) {
        stopAll(StopReason::Closed);
        scheduleNextPoll(generation);
        return;
    }
    if (!server_.has_value() && (dependencies_.authentication == nullptr || !dependencies_.authentication->hasToken())) {
        scheduleNextPoll(generation);
        return;
    }
    if (!server_.has_value()) {
        // The chosen server could not be reached before (boot without network, rejected server token).
        selectServer(wantedServerId_, [this, generation](const bool selected, const QString &message) {
            if (generation != generation_) return;
            if (selected) {
                log(QStringLiteral("Plex server selected: %1").arg(wantedServerId_));
                pollSessions();
                return;
            }
            lastError_ = message;
            scheduleNextPoll(generation);
            NotifyIfChanged();
        });
        return;
    }
    dependencies_.api->listSessions(*server_, [this, generation](const PlexApiError result,
                                                                 const QList<PlexSession> &sessions) {
        if (generation != generation_) return;
        // One line per change of what the server reports, so a stuck session is visible in the log.
        QStringList reported;
        for (const auto &session : sessions) {
            reported.append(QStringLiteral("key=%1 type=%2 user=%3 state=%4 selected=%5")
                                .arg(session.sessionKey, session.type, session.userId, session.state,
                                     selectedUsers_.contains(session.userId) ? QStringLiteral("yes") : QStringLiteral("no")));
        }
        const auto summary = result == PlexApiError::None
            ? QStringLiteral("Plex poll: %1 session(s) [%2]").arg(sessions.size()).arg(reported.join(QStringLiteral("; ")))
            : QStringLiteral("Plex poll failed: %1").arg(result == PlexApiError::Unauthorized ? QStringLiteral("unauthorized")
                                                         : result == PlexApiError::Unavailable ? QStringLiteral("unavailable")
                                                                                               : QStringLiteral("invalid-response"));
        if (summary != lastPollSummary_) {
            lastPollSummary_ = summary;
            log(summary);
        }
        switch (result) {
        case PlexApiError::None:
            lastError_.clear();
            consecutiveFailures_ = 0;
            answered_ = true;
            applySessions(sessions);
            scheduleNextPoll(generation);
            NotifyIfChanged();
            return;
        case PlexApiError::Unauthorized:
            // The server token may have rotated: drop it and rediscover the server after a long pause.
            lastError_ = tr("The Plex server rejected the login. Reconnect Plex.");
            stopAll(StopReason::Unavailable);
            server_.reset();
            consecutiveFailures_ = 0;
            scheduleNextPoll(generation, UnauthorizedRetrySeconds * 1000);
            NotifyIfChanged();
            return;
        case PlexApiError::Unavailable:
        case PlexApiError::InvalidResponse:
            lastError_ = tr("The Plex server is unavailable.");
            // A single timeout must not reset the playback counted so far; the 60 s gap cap
            // already keeps the missing interval from counting.
            if (++consecutiveFailures_ >= FailuresBeforeSessionsEnd) stopAll(StopReason::Unavailable);
            scheduleNextPoll(generation);
            NotifyIfChanged();
            return;
        }
    });
}

void PlexPlugin::scheduleNextPoll(const quint64 generation, const int delayMs) {
    if (!polling_ || generation != generation_ || !dependencies_.schedule) return;
    dependencies_.schedule(delayMs >= 0 ? delayMs : pollSeconds_ * 1000, [this, generation] {
        if (polling_ && generation == generation_) pollSessions();
    });
}

void PlexPlugin::applySessions(const QList<PlexSession> &sessions) {
    const auto observedAt = now();
    // Plex keeps a closed session listed as "paused" for a while and opens a new one when the same
    // episode is reopened. Per user + device + episode, only the newest session key is real.
    const auto isNewer = [](const QString &left, const QString &right) {
        bool leftNumeric = false;
        bool rightNumeric = false;
        const auto leftNumber = left.toLongLong(&leftNumeric);
        const auto rightNumber = right.toLongLong(&rightNumeric);
        return leftNumeric && rightNumeric ? leftNumber > rightNumber : left > right;
    };
    QHash<QString, QString> newestByPlayback;
    for (const auto &plexSession : sessions) {
        if (!IsVideo(plexSession)) continue;
        const auto playback = PlaybackKey(plexSession);
        const auto current = newestByPlayback.value(playback);
        if (current.isEmpty() || isNewer(plexSession.sessionKey, current)) newestByPlayback.insert(playback, plexSession.sessionKey);
    }
    QSet<QString> replaced;
    QSet<QString> seen;
    for (const auto &plexSession : sessions) {
        if (!IsVideo(plexSession) || !selectedUsers_.contains(plexSession.userId)) continue;
        const auto playback = PlaybackKey(plexSession);
        if (newestByPlayback.value(playback) != plexSession.sessionKey) {
            replaced.insert(PluginId + QLatin1Char(':') + server_->clientIdentifier + QLatin1Char(':') + plexSession.sessionKey);
            continue;
        }
        const auto candidate = CandidateFor(plexSession);
        // Session keys are only unique per server, so the server id is part of the identity.
        const auto sessionId = PlaybackSessionId::create(PluginId,
                                                         server_->clientIdentifier + QLatin1Char(':') + plexSession.sessionKey);
        if (!candidate.has_value() || !sessionId.has_value()) continue;
        const auto key = sessionId->key();
        seen.insert(key);

        const auto details = DetailsOf(plexSession);
        const auto tracked = tracked_.find(key);
        if (tracked == tracked_.end() || tracked->episodeKey != candidate->episodeKey()) {
            tracked_.insert(key, {.id = *sessionId, .episodeKey = candidate->episodeKey(), .details = details});
            log(QStringLiteral("Plex session started: %1 episode=%2 user=%3 device=%4 duration=%5")
                    .arg(key, candidate->episodeKey(), plexSession.userId, plexSession.playerId,
                         details.durationSeconds ? QStringLiteral("%1s").arg(*details.durationSeconds)
                                                 : QStringLiteral("unknown")));
            if (observer_) {
                observer_->onSessionStarted({.id = *sessionId,
                                             .userId = plexSession.userId,
                                             .deviceId = plexSession.playerId,
                                             .userName = plexSession.userName,
                                             .deviceName = plexSession.playerTitle,
                                             .title = plexSession.episodeTitle,
                                             .startedAt = observedAt,
                                             .details = details},
                                            *candidate);
            }
        } else if (tracked->details != details) {
            // Same session and episode: only the displayed metadata changed between polls.
            tracked->details = details;
            if (observer_) observer_->onSessionDetailsChanged(*sessionId, details);
        }
        if (observer_) {
            observer_->onSessionUpdated(*sessionId, {.position = std::chrono::seconds(plexSession.viewOffsetMs / 1000),
                                                     .state = StateOf(plexSession.state),
                                                     .available = true,
                                                     .observedAt = observedAt});
        }
    }
    for (auto entry = tracked_.begin(); entry != tracked_.end();) {
        if (seen.contains(entry.key())) {
            ++entry;
            continue;
        }
        const auto id = entry->id;
        const bool wasReplaced = replaced.contains(entry.key());
        log(QStringLiteral("Plex session stopped: %1 reason=%2")
                .arg(entry.key(), wasReplaced ? QStringLiteral("replaced-by-newer-session")
                                              : QStringLiteral("no-longer-reported")));
        entry = tracked_.erase(entry);
        if (observer_) observer_->onSessionStopped(id, wasReplaced ? StopReason::Replaced : StopReason::Closed);
    }
}

void PlexPlugin::stopAll(const StopReason reason) {
    const auto tracked = std::exchange(tracked_, {});
    for (const auto &session : tracked) {
        log(QStringLiteral("Plex session stopped: %1 reason=%2").arg(session.id.key(),
            reason == StopReason::Unavailable ? QStringLiteral("server-unavailable") : QStringLiteral("plugin-stopped")));
        if (observer_) observer_->onSessionStopped(session.id, reason);
    }
}

QDateTime PlexPlugin::now() const {
    return dependencies_.clock ? dependencies_.clock() : QDateTime::currentDateTimeUtc();
}

void PlexPlugin::LogSelectionFailure(const QString &serverId, const QString &reason) {
    const auto failure = QStringLiteral("server=%1 reason=%2").arg(serverId, reason);
    // Every poll tries again while the server is not found.
    if (std::exchange(lastSelectionFailure_, failure) == failure) return;
    log(QStringLiteral("Plex server selection failed: %1").arg(failure));
}

void PlexPlugin::log(const QString &message) const {
    if (dependencies_.log) dependencies_.log(message);
}
