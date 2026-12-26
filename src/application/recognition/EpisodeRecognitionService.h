#ifndef HAIKENANIME_EPISODERECOGNITIONSERVICE_H
#define HAIKENANIME_EPISODERECOGNITIONSERVICE_H

#include <QString>

#include <functional>
#include <memory>

#include "../library/LocalMediaCatalogIndex.h"
#include "../media/IMediaReader.h"
#include "ActiveSessionRegistry.h"
#include "IPlaybackPlugin.h"
#include "PlaybackObservationService.h"
#include "PluginRegistry.h"
#include "ProgressDecisionService.h"
#include "RecognitionHistoryService.h"

/// Associates a plugin candidate with the local library (fills mediaId when the title matches).
class IEpisodeCandidateResolver {
public:
    virtual ~IEpisodeCandidateResolver() = default;

    [[nodiscard]] virtual EpisodeCandidate resolve(const EpisodeCandidate &candidate) = 0;
};

/// Resolves candidate titles against the local catalog with the library title matcher.
class CatalogEpisodeCandidateResolver final : public IEpisodeCandidateResolver {
public:
    /// `log` receives why an item was not associated; `warning`, why the library could not be read.
    explicit CatalogEpisodeCandidateResolver(IMediaReader &reader, std::function<void(const QString &)> log = {},
                                             std::function<void(const QString &)> warning = {});

    [[nodiscard]] EpisodeCandidate resolve(const EpisodeCandidate &candidate) override;
    /// Drops the cached catalog; the next resolve reads the library again (call after the library changes).
    void invalidate();

private:
    [[nodiscard]] EpisodeCandidate resolveNumbered(const EpisodeCandidate &candidate) const;
    [[nodiscard]] EpisodeCandidate resolveUnnumbered(const EpisodeCandidate &candidate) const;
    [[nodiscard]] EpisodeCandidate associate(const EpisodeCandidate &candidate, int mediaId,
                                             std::optional<int> season, std::optional<int> episode) const;
    [[nodiscard]] EpisodeCandidate leaveUnassociated(const EpisodeCandidate &candidate, const QString &reason) const;

    IMediaReader &reader_;
    std::function<void(const QString &)> log_;
    std::function<void(const QString &)> warning_;
    // Reading the whole library costs ~0.35 s; titles only need it again when the library changes.
    LocalMediaCatalogIndex index_;
    bool catalogLoaded_ = false;
};

/// Pipeline: plugin events → library association → continuous-playback policy → progress decision
/// → history (+ AniList outbox through the progress writer). Owns no plugin.
class EpisodeRecognitionService final : public IPlaybackObserver {
public:
    EpisodeRecognitionService(PluginRegistry &registry, IEpisodeCandidateResolver &resolver,
                              ProgressDecisionService &decisions, RecognitionHistoryService &history,
                              RecognitionPolicy policy, std::function<void(const QString &)> diagnostics = {});
    ~EpisodeRecognitionService() override;

    void start();
    /// Stops every plugin (IPC, polling, timers) and ignores late events. Safe to call twice.
    void stop();
    void setPolicy(const RecognitionPolicy &policy);
    [[nodiscard]] const RecognitionPolicy &policy() const { return observation_->policy(); }
    [[nodiscard]] bool isRunning() const { return running_; }
    [[nodiscard]] const ActiveSessionRegistry &activeSessions() const { return activeSessions_; }
    [[nodiscard]] ActiveSessionRegistry &activeSessions() { return activeSessions_; }

    void onSessionStarted(const PlaybackSession &session, const EpisodeCandidate &candidate) override;
    void onSessionUpdated(const PlaybackSessionId &sessionId, const PlaybackSnapshot &snapshot) override;
    void onSessionStopped(const PlaybackSessionId &sessionId, StopReason reason) override;
    void onSessionDetailsChanged(const PlaybackSessionId &sessionId, const EpisodeDetails &details) override;

private:
    void complete(const PlaybackSession &session, const EpisodeCandidate &candidate);
    void report(const QString &message) const;

    PluginRegistry &registry_;
    IEpisodeCandidateResolver &resolver_;
    ProgressDecisionService &decisions_;
    RecognitionHistoryService &history_;
    std::function<void(const QString &)> diagnostics_;
    std::unique_ptr<PlaybackObservationService> observation_;
    ActiveSessionRegistry activeSessions_;
    bool running_ = false;
};

#endif // HAIKENANIME_EPISODERECOGNITIONSERVICE_H
