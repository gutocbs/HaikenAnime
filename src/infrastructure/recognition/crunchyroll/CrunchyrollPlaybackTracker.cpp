#include "CrunchyrollPlaybackTracker.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace {
const auto PluginId = QStringLiteral("crunchyroll");
/// The metadata is structured, but the series still has to be matched to the local library (as with Plex).
constexpr double StructuredMetadataConfidence = 0.9;

/// Crunchyroll may repeat an item; only its latest entry describes the current state.
QHash<QString, CrunchyrollHistoryItem> LatestById(const QList<CrunchyrollHistoryItem> &items) {
    QHash<QString, CrunchyrollHistoryItem> latest;
    for (const auto &item : items) {
        const auto found = latest.constFind(item.contentId);
        if (found == latest.cend() || item.datePlayed > found->datePlayed) latest.insert(item.contentId, item);
    }
    return latest;
}

QString DurationText(const std::optional<int> seconds) {
    return seconds ? QStringLiteral("%1s").arg(*seconds) : QStringLiteral("unknown");
}

/// Continuous playback, allowing double speed and one late playhead update in either direction.
bool IsContinuous(const qint64 advance, const qint64 elapsed) {
    constexpr auto step = CrunchyrollPlaybackTracker::PlayheadStepSeconds;
    return advance > 0 && advance <= 2 * elapsed + step && 2 * (advance + step) >= elapsed;
}
}

std::optional<EpisodeCandidate> CandidateFor(const CrunchyrollHistoryItem &item) {
    EpisodeCandidateData data{.title = item.seriesTitle, .confidence = StructuredMetadataConfidence};
    switch (item.kind) {
    case CrunchyrollKind::Unknown:
        return std::nullopt;
    case CrunchyrollKind::Movie:
        data.specificTitles = {item.title};
        data.isMovie = true;
        break;
    case CrunchyrollKind::Episode:
        data.season = item.seasonNumber;
        // Episode 0 is a prologue or special: AniList numbers episodes from 1.
        if (item.episodeNumber.value_or(0) >= 1) data.episode = item.episodeNumber;
        if (!data.episode || data.season == 0) {
            data.specificTitles = {item.seasonTitle, item.title};
            data.specialLabel = item.displayNumber;
        }
        break;
    }
    return EpisodeCandidate::create(std::move(data));
}

CrunchyrollPlaybackTracker::CrunchyrollPlaybackTracker(std::function<void(const QString &)> log)
    : log_(std::move(log)) {}

void CrunchyrollPlaybackTracker::Apply(const QList<CrunchyrollHistoryItem> &items, const QDateTime &observedAt,
                                       IPlaybackObserver &observer) {
    const auto current = LatestById(items);
    if (!reference_) {
        reference_ = current;
        if (const auto playing = PlayingNow(current.values(), observedAt)) StartSession(*playing, observedAt, observer);
        return;
    }
    // Checked before new evidence: hours without polling (suspended computer) end the old session.
    if (session_ && session_->lastEvidenceAt.secsTo(observedAt) >= CloseSeconds) Stop(StopReason::Closed, observer);

    if (const auto evidence = LatestEvidence(current.values())) {
        if (session_ && session_->item.contentId == evidence->contentId) {
            Advance(*evidence, observedAt, observer);
        } else {
            Stop(StopReason::Replaced, observer);
            StartSession(*evidence, observedAt, observer);
        }
    } else if (session_ && !session_->paused && session_->lastEvidenceAt.secsTo(observedAt) >= PauseSeconds) {
        session_->paused = true;
        if (session_->id) Log(QStringLiteral("Crunchyroll session paused: %1").arg(session_->id->key()));
        // The last proof of playback, so the silence since then is not counted.
        Report(PlaybackState::Paused, session_->lastEvidenceAt, observer);
    }
    reference_ = current;
}

void CrunchyrollPlaybackTracker::Stop(const StopReason reason, IPlaybackObserver &observer) {
    if (!session_) return;
    const auto id = session_->id;
    session_.reset();
    if (!id) return;
    Log(QStringLiteral("Crunchyroll session stopped: %1").arg(id->key()));
    observer.onSessionStopped(*id, reason);
}

void CrunchyrollPlaybackTracker::Reset() {
    reference_.reset();
    session_.reset();
    recentKeys_.clear();
    loggedItems_.clear();
}

std::optional<CrunchyrollHistoryItem> CrunchyrollPlaybackTracker::PlayingNow(
    const QList<CrunchyrollHistoryItem> &items, const QDateTime &observedAt) {
    std::optional<CrunchyrollHistoryItem> latest;
    for (const auto &item : items) {
        if (std::abs(item.datePlayed.secsTo(observedAt)) > PauseSeconds) continue;
        if (!latest || item.datePlayed > latest->datePlayed) latest = item;
    }
    return latest;
}

std::optional<CrunchyrollHistoryItem> CrunchyrollPlaybackTracker::LatestEvidence(
    const QList<CrunchyrollHistoryItem> &items) const {
    QDateTime newestReference;
    for (const auto &item : *reference_) {
        if (!newestReference.isValid() || item.datePlayed > newestReference) newestReference = item.datePlayed;
    }
    std::optional<CrunchyrollHistoryItem> latest;
    for (const auto &item : items) {
        const auto known = reference_->constFind(item.contentId);
        // An unknown item is new playback only when it is newer than everything seen before;
        // otherwise it is an old entry that came back into the returned page.
        const bool isEvidence = known != reference_->cend()
            ? item.playheadSeconds != known->playheadSeconds
            : !newestReference.isValid() || item.datePlayed > newestReference;
        if (isEvidence && (!latest || item.datePlayed > latest->datePlayed)) latest = item;
    }
    return latest;
}

void CrunchyrollPlaybackTracker::StartSession(const CrunchyrollHistoryItem &item, const QDateTime &observedAt,
                                              IPlaybackObserver &observer) {
    session_ = Session{.item = item, .id = std::nullopt, .lastEvidenceAt = observedAt};
    const auto candidate = CandidateFor(item);
    if (!candidate) {
        if (!loggedItems_.contains(item.contentId)) {
            loggedItems_.insert(item.contentId);
            Log(QStringLiteral("Crunchyroll item not reported: content=%1 number=%2 reason=%3")
                    .arg(item.contentId, item.displayNumber,
                         item.kind == CrunchyrollKind::Unknown ? QStringLiteral("unknown-kind")
                                                               : QStringLiteral("no-title")));
        }
        return;
    }
    recentKeys_.removeIf([&](const QHash<QString, RecentKey>::iterator entry) {
        return entry->lastEvidenceAt.secsTo(observedAt) > SessionReuseSeconds;
    });
    auto &recent = recentKeys_[item.contentId];
    if (recent.key.isEmpty()) {
        recent.key = QStringLiteral("%1:%2").arg(item.contentId).arg(observedAt.toSecsSinceEpoch());
    }
    recent.lastEvidenceAt = observedAt;
    session_->id = PlaybackSessionId::create(PluginId, recent.key);
    Log(QStringLiteral("Crunchyroll session started: %1 episode=%2 duration=%3")
            .arg(session_->id->key(), candidate->episodeKey(), DurationText(item.durationSeconds)));
    observer.onSessionStarted({.id = *session_->id,
                               .title = item.title,
                               .startedAt = observedAt,
                               .details = {.sourceTitle = item.seriesTitle,
                                           .title = item.title,
                                           .durationSeconds = item.durationSeconds}},
                              *candidate);
    Report(PlaybackState::Playing, observedAt, observer);
}

void CrunchyrollPlaybackTracker::Advance(const CrunchyrollHistoryItem &item, const QDateTime &observedAt,
                                         IPlaybackObserver &observer) {
    const auto advance = qint64{item.playheadSeconds} - session_->item.playheadSeconds;
    const auto elapsed = std::max<qint64>(0, session_->lastEvidenceAt.secsTo(observedAt));
    // A manual seek proves playback now, but not since the last evidence.
    if (!session_->paused && !IsContinuous(advance, elapsed)) {
        Report(PlaybackState::Paused, session_->lastEvidenceAt, observer);
    }
    if (session_->paused && session_->id) {
        Log(QStringLiteral("Crunchyroll session resumed: %1").arg(session_->id->key()));
    }
    session_->item = item;
    session_->lastEvidenceAt = observedAt;
    session_->paused = false;
    if (session_->id) recentKeys_[item.contentId].lastEvidenceAt = observedAt;
    Report(PlaybackState::Playing, observedAt, observer);
}

void CrunchyrollPlaybackTracker::Report(const PlaybackState state, const QDateTime &observedAt,
                                        IPlaybackObserver &observer) const {
    if (!session_->id) return;
    observer.onSessionUpdated(*session_->id, {.position = std::chrono::seconds(session_->item.playheadSeconds),
                                              .state = state,
                                              .observedAt = observedAt});
}

void CrunchyrollPlaybackTracker::Log(const QString &message) const {
    if (log_) log_(message);
}
