#include "EpisodeRecognitionService.h"

#include "../library/LocalMediaResolver.h"

#include <utility>

CatalogEpisodeCandidateResolver::CatalogEpisodeCandidateResolver(IMediaReader &reader,
                                                                 std::function<void(const QString &)> log,
                                                                 std::function<void(const QString &)> warning)
    : reader_(reader), log_(std::move(log)), warning_(std::move(warning)) {}

EpisodeCandidate CatalogEpisodeCandidateResolver::resolve(const EpisodeCandidate &candidate) {
    if (!catalogLoaded_) {
        QList<Media> catalog;
        QString error;
        // A failed read is not cached: the next session tries again.
        if (!reader_.readAll(catalog, error)) {
            if (warning_) warning_(QStringLiteral("The library could not be read: %1").arg(error));
            if (!candidate.mediaId() || candidate.episode() != 1) return candidate;
            // It may be a movie: the stricter rule cannot complete it after only the minimum time.
            auto unknownType = candidate.data();
            unknownType.isSingleEpisode = true;
            return EpisodeCandidate::create(std::move(unknownType)).value_or(candidate);
        }
        index_ = LocalMediaCatalogIndex(catalog);
        catalogLoaded_ = true;
    }
    if (candidate.mediaId()) return associate(candidate, *candidate.mediaId(), candidate.season(), candidate.episode());
    if (candidate.season() == 0) {
        // Season 0 numbers the specials of a series, not its episodes.
        auto special = candidate.data();
        special.season.reset();
        special.episode.reset();
        if (special.specialLabel.isEmpty() && candidate.episode()) {
            special.specialLabel = QString::number(*candidate.episode());
        }
        return resolveUnnumbered(EpisodeCandidate::create(std::move(special)).value_or(candidate));
    }
    return candidate.episode() ? resolveNumbered(candidate) : resolveUnnumbered(candidate);
}

EpisodeCandidate CatalogEpisodeCandidateResolver::resolveNumbered(const EpisodeCandidate &candidate) const {
    // Same title matcher the local library uses, so Plex titles and file names agree.
    const auto match = LocalMediaResolver().resolve({.state = LocalRecognitionState::Recognized,
                                                     .extractedTitle = candidate.title(),
                                                     .season = candidate.season(),
                                                     .episode = candidate.episode()}, index_);
    // Only an association carries a media id.
    if (match.mediaId <= 0) return leaveUnassociated(candidate, match.diagnostic);
    return associate(candidate, match.mediaId, candidate.season(), candidate.episode());
}

EpisodeCandidate CatalogEpisodeCandidateResolver::resolveUnnumbered(const EpisodeCandidate &candidate) const {
    const auto mainTitle = LocalMediaCatalogIndex::NormalizeTitle(candidate.title());
    QStringList titles;
    for (const auto &title : candidate.specificTitles()) titles.append(LocalMediaCatalogIndex::NormalizeTitle(title));
    // The label tells it is one of several specials, so the series title cannot mean "the only episode",
    // even when the source repeats it as the season title.
    titles.removeAll(mainTitle);
    if (candidate.specialLabel().isEmpty()) titles.append(mainTitle);
    for (const auto &title : titles) {
        const auto matches = index_.findSingleEpisodeAnime(title);
        if (matches.size() > 1) {
            return leaveUnassociated(candidate, QStringLiteral("Multiple single-episode media match the title."));
        }
        if (matches.size() == 1) return associate(candidate, matches.first(), std::nullopt, 1);
    }
    // Names that carry several titles, once nothing has the whole text.
    for (const auto &title : candidate.specificTitles() + QStringList{candidate.title()}) {
        if (!titles.contains(LocalMediaCatalogIndex::NormalizeTitle(title))) continue;
        const auto matches = MatchAlternativeTitles(title, [&](const QString &alternative) -> QList<int> {
            const auto normalized = LocalMediaCatalogIndex::NormalizeTitle(alternative);
            // The same exception as above: the title of the series is not the title of one of its specials.
            if (!candidate.specialLabel().isEmpty() && normalized == mainTitle) return {};
            return index_.findSingleEpisodeAnime(normalized);
        });
        if (matches.size() > 1) {
            return leaveUnassociated(candidate, QStringLiteral("Multiple single-episode media match the titles."));
        }
        if (matches.size() == 1) return associate(candidate, *matches.cbegin(), std::nullopt, 1);
    }
    if (candidate.isMovie()) {
        return leaveUnassociated(candidate, QStringLiteral("No single-episode media matches the movie title."));
    }
    // The matcher only accepts numbered items; the number is not used to choose the series.
    const auto series = LocalMediaResolver().resolve({.state = LocalRecognitionState::Recognized,
                                                      .extractedTitle = candidate.title(),
                                                      .season = candidate.season(),
                                                      .episode = 1}, index_);
    if (series.mediaId <= 0) return leaveUnassociated(candidate, series.diagnostic);
    return associate(candidate, series.mediaId, candidate.season(), std::nullopt);
}

EpisodeCandidate CatalogEpisodeCandidateResolver::associate(const EpisodeCandidate &candidate, const int mediaId,
                                                            const std::optional<int> season,
                                                            const std::optional<int> episode) const {
    auto associated = candidate.data();
    associated.mediaId = mediaId;
    associated.season = season;
    associated.episode = episode;
    associated.isSingleEpisode = index_.isSingleEpisode(mediaId);
    const auto result = EpisodeCandidate::create(std::move(associated)).value_or(candidate);
    if (log_) {
        log_(QStringLiteral("'%1' was associated with media %2: %3")
                 .arg(candidate.title(), QString::number(mediaId), result.episodeKey()));
    }
    return result;
}

EpisodeCandidate CatalogEpisodeCandidateResolver::leaveUnassociated(const EpisodeCandidate &candidate,
                                                                    const QString &reason) const {
    if (log_) log_(QStringLiteral("'%1' was not associated with the library: %2").arg(candidate.title(), reason));
    return candidate;
}

void CatalogEpisodeCandidateResolver::invalidate() {
    index_ = {};
    catalogLoaded_ = false;
}

EpisodeRecognitionService::EpisodeRecognitionService(PluginRegistry &registry, IEpisodeCandidateResolver &resolver,
                                                     ProgressDecisionService &decisions,
                                                     RecognitionHistoryService &history, const RecognitionPolicy policy,
                                                     std::function<void(const QString &)> diagnostics)
    : registry_(registry), resolver_(resolver), decisions_(decisions), history_(history),
      diagnostics_(std::move(diagnostics)) {
    observation_ = std::make_unique<PlaybackObservationService>(
        policy, ObservationCallbacks{
                    // A session closed before it counts as watched is not recorded.
                    .completed = [this](const PlaybackSession &session, const EpisodeCandidate &candidate) {
                        complete(session, candidate);
                    },
                    .durationUnknown = [this](const PlaybackSession &session, const EpisodeCandidate &candidate) {
                        QString error;
                        if (!history_.recordDurationUnknown(session, candidate, error)) {
                            report(QStringLiteral("Recognition history could not be saved for %1: %2")
                                       .arg(session.id.key(), error));
                        }
                    }});
    decisions_.setPolicy(policy);
}

EpisodeRecognitionService::~EpisodeRecognitionService() {
    stop();
}

void EpisodeRecognitionService::start() {
    if (running_) return;
    running_ = true;
    for (auto *plugin : registry_.plugins()) plugin->Observe(*this);
}

void EpisodeRecognitionService::stop() {
    if (!running_) return;
    // Plugins report their last stop events while running_ is still true, then late events are dropped.
    for (auto *plugin : registry_.plugins()) plugin->Stop();
    running_ = false;
    activeSessions_.clear();
}

void EpisodeRecognitionService::setPolicy(const RecognitionPolicy &policy) {
    observation_->setPolicy(policy);
    decisions_.setPolicy(policy);
}

void EpisodeRecognitionService::onSessionStarted(const PlaybackSession &session, const EpisodeCandidate &candidate) {
    if (!running_) return;
    const auto resolved = resolver_.resolve(candidate);
    observation_->start(session, resolved);
    activeSessions_.start(session, resolved);
}

void EpisodeRecognitionService::onSessionUpdated(const PlaybackSessionId &sessionId, const PlaybackSnapshot &snapshot) {
    if (!running_) return;
    observation_->update(sessionId, snapshot);
    activeSessions_.updateState(sessionId, snapshot.state);
}

void EpisodeRecognitionService::onSessionStopped(const PlaybackSessionId &sessionId, const StopReason reason) {
    if (!running_) return;
    observation_->stop(sessionId, reason);
    activeSessions_.stop(sessionId);
}

void EpisodeRecognitionService::complete(const PlaybackSession &session, const EpisodeCandidate &candidate) {
    const auto decision = decisions_.evaluate(candidate);
    QString error;
    if (!history_.record(session, candidate, decision, error)) {
        report(QStringLiteral("Recognition history could not be saved for %1: %2").arg(session.id.key(), error));
    }
}

void EpisodeRecognitionService::report(const QString &message) const {
    if (diagnostics_) diagnostics_(message);
}

void EpisodeRecognitionService::onSessionDetailsChanged(const PlaybackSessionId &sessionId,
                                                        const EpisodeDetails &details) {
    if (!running_) return;
    observation_->updateDetails(sessionId, details);
    activeSessions_.updateDetails(sessionId, details);
}
