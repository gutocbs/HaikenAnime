#ifndef HAIKENANIME_MPVSESSIONREPORTER_H
#define HAIKENANIME_MPVSESSIONREPORTER_H

#include <QDateTime>
#include <QJsonValue>
#include <QString>

#include <chrono>
#include <functional>

#include "../../../application/recognition/IPlaybackPlugin.h"

/// Turns the properties mpv reports about one file into the events of one playback session.
class MpvSessionReporter final {
public:
    struct Dependencies {
        /// Current observer; may return null.
        std::function<IPlaybackObserver *()> observer;
        std::function<QDateTime()> clock;
        /// Receives the duration of the session; optional.
        std::function<void(const QString &)> info;
    };

    MpvSessionReporter(Dependencies dependencies, PlaybackSession session, EpisodeCandidate candidate);

    [[nodiscard]] const PlaybackSession &Session() const { return session_; }
    [[nodiscard]] bool IsFinished() const { return finished_; }
    /// Playback can be observed from now on; nothing is reported before this.
    void Start();
    /// Handles pause, time-pos, media-title and duration; other properties are ignored.
    void OnProperty(const QString &name, const QJsonValue &data);
    /// Ends the session once; a session that never started ends in silence.
    void Finish(StopReason reason);

private:
    void OnDetail(const QString &name, const QJsonValue &data);

    Dependencies dependencies_;
    PlaybackSession session_;
    EpisodeCandidate candidate_;
    bool started_ = false;
    bool finished_ = false;
    PlaybackState state_ = PlaybackState::Playing;
    std::chrono::seconds position_{0};
    QDateTime lastPositionReportAt_;
};

/// True when both paths name the same file, whatever the separators and the case.
[[nodiscard]] bool IsSameMpvFile(const QString &left, const QString &right);
[[nodiscard]] StopReason StopReasonForMpvEndFile(const QString &reason);

#endif // HAIKENANIME_MPVSESSIONREPORTER_H
