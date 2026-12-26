#ifndef HAIKENANIME_PLAYBACKOBSERVATIONSERVICE_H
#define HAIKENANIME_PLAYBACKOBSERVATIONSERVICE_H

#include <QDateTime>
#include <QHash>
#include <QString>

#include <chrono>
#include <functional>

#include "../../domain/recognition/EpisodeCandidate.h"
#include "../../domain/recognition/PlaybackSession.h"
#include "../../domain/recognition/RecognitionPolicy.h"

struct ObservationCallbacks final {
    /// Called exactly once per observation when the playback meets the policy.
    std::function<void(const PlaybackSession &, const EpisodeCandidate &)> completed;
    /// Called when an observation ends before the threshold; progress must not change.
    std::function<void(const PlaybackSession &, const EpisodeCandidate &, StopReason)> incomplete;
    /// Called instead of `incomplete` when only the duration was missing to decide.
    std::function<void(const PlaybackSession &, const EpisodeCandidate &)> durationUnknown;
};

/// Accumulates continuous playback per session from plugin snapshots. Time comes from snapshot
/// timestamps (or the injected clock), never from sleeps, and pauses or gaps do not count.
class PlaybackObservationService final {
public:
    static constexpr std::chrono::seconds DefaultMaximumObservationGap{60};

    PlaybackObservationService(RecognitionPolicy policy, ObservationCallbacks callbacks,
                               std::function<QDateTime()> clock = {});

    void setPolicy(const RecognitionPolicy &policy);
    [[nodiscard]] const RecognitionPolicy &policy() const { return policy_; }

    /// Starts observing; the same episode again keeps progress, a different one replaces it.
    void start(const PlaybackSession &session, const EpisodeCandidate &candidate);
    void update(const PlaybackSessionId &sessionId, const PlaybackSnapshot &snapshot);
    /// Replaces the details of an active session (mpv learns the duration after the start).
    void updateDetails(const PlaybackSessionId &sessionId, const EpisodeDetails &details);
    void stop(const PlaybackSessionId &sessionId, StopReason reason);

    [[nodiscard]] bool isObserving(const PlaybackSessionId &sessionId) const;
    [[nodiscard]] std::chrono::seconds accumulatedPlayback(const PlaybackSessionId &sessionId) const;

private:
    struct Observation {
        PlaybackSession session;
        EpisodeCandidate candidate;
        PlaybackState state = PlaybackState::Playing;
        QDateTime lastObservedAt;
        std::chrono::seconds accumulated{0};
        std::chrono::seconds position{0};
        bool completed = false;
    };

    [[nodiscard]] QDateTime now() const;
    [[nodiscard]] CompletionCheck check(const Observation &observation) const;
    void finish(const QString &key, StopReason reason);

    RecognitionPolicy policy_;
    ObservationCallbacks callbacks_;
    std::function<QDateTime()> clock_;
    QHash<QString, Observation> observations_;
};

#endif // HAIKENANIME_PLAYBACKOBSERVATIONSERVICE_H
