#ifndef HAIKENANIME_RECOGNITIONPOLICY_H
#define HAIKENANIME_RECOGNITIONPOLICY_H

#include "EpisodeCandidate.h"

#include <chrono>
#include <optional>

/// How much of the video must be reached, in percent (0..100). 0 asks only for the minimum time.
struct CompletionPercents final {
    /// Movies and media with exactly one episode.
    int singleEpisode = 80;
    /// Episodes of a series, and specials without their own entry.
    int episode = 0;
};

enum class CompletionCheck { NotReached, Reached, DurationUnknown };

/// User-configurable rules deciding when an observed playback counts as watched.
class RecognitionPolicy final {
public:
    static constexpr int DefaultMinimumPlaybackSeconds = 180;
    static constexpr double DefaultMinimumConfidence = 0.8;

    RecognitionPolicy() = default;

    /// Returns a policy only for a positive duration, a confidence within [0, 1] and percents within [0, 100].
    [[nodiscard]] static std::optional<RecognitionPolicy> create(
        int minimumPlaybackSeconds, double minimumConfidence = DefaultMinimumConfidence,
        const CompletionPercents &percents = {});

    [[nodiscard]] int minimumPlaybackSeconds() const { return m_minimumPlaybackSeconds; }
    [[nodiscard]] double minimumConfidence() const { return m_minimumConfidence; }
    [[nodiscard]] const CompletionPercents &completionPercents() const { return m_percents; }
    [[nodiscard]] bool hasReachedThreshold(std::chrono::seconds continuousPlayback) const;
    /// Whether the item counts as watched: minimum continuous playback and, when a percent applies, the position.
    /// DurationUnknown means only the duration is missing; zero and negative durations are unknown.
    [[nodiscard]] CompletionCheck checkCompletion(const EpisodeCandidate &candidate, std::chrono::seconds playback,
                                                  std::chrono::seconds position,
                                                  std::optional<int> durationSeconds) const;
    [[nodiscard]] bool isConfident(const EpisodeCandidate &candidate) const;

private:
    RecognitionPolicy(int minimumPlaybackSeconds, double minimumConfidence, const CompletionPercents &percents);

    int m_minimumPlaybackSeconds = DefaultMinimumPlaybackSeconds;
    double m_minimumConfidence = DefaultMinimumConfidence;
    CompletionPercents m_percents;
};

#endif // HAIKENANIME_RECOGNITIONPOLICY_H
