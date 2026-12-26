#ifndef HAIKENANIME_CRUNCHYROLLPLAYBACKTRACKER_H
#define HAIKENANIME_CRUNCHYROLLPLAYBACKTRACKER_H

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <functional>
#include <optional>

#include "../../../application/recognition/IPlaybackPlugin.h"
#include "CrunchyrollTypes.h"

/// Movies and specials have no episode number; specials keep the original one as their label. Empty for an
/// unknown kind of item or one without a title, which is tracked but not reported.
[[nodiscard]] std::optional<EpisodeCandidate> CandidateFor(const CrunchyrollHistoryItem &item);

/// Turns consecutive watch histories into playback events. Only a changed playhead proves playback;
/// the first history of a run is a reference, except for an item played moments ago.
class CrunchyrollPlaybackTracker final {
public:
    static constexpr int PauseSeconds = 75;
    static constexpr int CloseSeconds = 300;
    /// Step in which Crunchyroll updates the playhead.
    static constexpr int PlayheadStepSeconds = 30;
    /// The same item within this time keeps its session key, so a long break is not a second record.
    static constexpr int SessionReuseSeconds = 6 * 60 * 60;

    explicit CrunchyrollPlaybackTracker(std::function<void(const QString &)> log = {});

    void Apply(const QList<CrunchyrollHistoryItem> &items, const QDateTime &observedAt, IPlaybackObserver &observer);
    /// Ends the current session and keeps the reference.
    void Stop(StopReason reason, IPlaybackObserver &observer);
    /// Forgets everything, e.g. after another login. Call Stop() first to end the current session.
    void Reset();

private:
    struct Session {
        CrunchyrollHistoryItem item;
        /// Empty when the item cannot be reported (unknown kind or no title).
        std::optional<PlaybackSessionId> id;
        QDateTime lastEvidenceAt;
        bool paused = false;
    };
    struct RecentKey {
        QString key;
        QDateTime lastEvidenceAt;
    };

    /// What was playing when observation began. A wrong computer clock only delays it to the next change.
    [[nodiscard]] static std::optional<CrunchyrollHistoryItem> PlayingNow(const QList<CrunchyrollHistoryItem> &items,
                                                                          const QDateTime &observedAt);
    [[nodiscard]] std::optional<CrunchyrollHistoryItem> LatestEvidence(
        const QList<CrunchyrollHistoryItem> &items) const;
    void StartSession(const CrunchyrollHistoryItem &item, const QDateTime &observedAt, IPlaybackObserver &observer);
    void Advance(const CrunchyrollHistoryItem &item, const QDateTime &observedAt, IPlaybackObserver &observer);
    void Report(PlaybackState state, const QDateTime &observedAt, IPlaybackObserver &observer) const;
    void Log(const QString &message) const;

    std::function<void(const QString &)> log_;
    std::optional<QHash<QString, CrunchyrollHistoryItem>> reference_;
    std::optional<Session> session_;
    QHash<QString, RecentKey> recentKeys_;
    QSet<QString> loggedItems_;
};

#endif // HAIKENANIME_CRUNCHYROLLPLAYBACKTRACKER_H
