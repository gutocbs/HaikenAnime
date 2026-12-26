#include "RecognitionPolicy.h"

#include <algorithm>

namespace {
/// The position arrives in steps, so the last one is rarely the duration: the end starts this early.
constexpr qint64 EndSlackSeconds = 90;
constexpr qint64 EndSlackPercent = 10;

bool IsPercent(const int value) {
    return value >= 0 && value <= 100;
}
}

RecognitionPolicy::RecognitionPolicy(const int minimumPlaybackSeconds, const double minimumConfidence,
                                     const CompletionPercents &percents)
    : m_minimumPlaybackSeconds(minimumPlaybackSeconds), m_minimumConfidence(minimumConfidence), m_percents(percents) {}

std::optional<RecognitionPolicy> RecognitionPolicy::create(const int minimumPlaybackSeconds,
                                                           const double minimumConfidence,
                                                           const CompletionPercents &percents) {
    if (minimumPlaybackSeconds <= 0) return std::nullopt;
    if (minimumConfidence < 0.0 || minimumConfidence > 1.0) return std::nullopt;
    if (!IsPercent(percents.singleEpisode) || !IsPercent(percents.episode)) return std::nullopt;
    return RecognitionPolicy(minimumPlaybackSeconds, minimumConfidence, percents);
}

bool RecognitionPolicy::hasReachedThreshold(const std::chrono::seconds continuousPlayback) const {
    return continuousPlayback.count() >= m_minimumPlaybackSeconds;
}

CompletionCheck RecognitionPolicy::checkCompletion(const EpisodeCandidate &candidate,
                                                   const std::chrono::seconds playback,
                                                   const std::chrono::seconds position,
                                                   const std::optional<int> durationSeconds) const {
    if (!hasReachedThreshold(playback)) return CompletionCheck::NotReached;
    const bool single = candidate.isSingleEpisode() || (candidate.isMovie() && !candidate.mediaId().has_value());
    const int percent = single ? m_percents.singleEpisode : m_percents.episode;
    if (percent == 0) return CompletionCheck::Reached;
    if (durationSeconds.value_or(0) <= 0) return CompletionCheck::DurationUnknown;
    const qint64 duration = *durationSeconds;
    const auto end = duration - std::min(EndSlackSeconds, duration * EndSlackPercent / 100);
    const auto required = std::min(duration * percent / 100, end);
    return position.count() >= required ? CompletionCheck::Reached : CompletionCheck::NotReached;
}

bool RecognitionPolicy::isConfident(const EpisodeCandidate &candidate) const {
    return candidate.confidence() >= m_minimumConfidence;
}
