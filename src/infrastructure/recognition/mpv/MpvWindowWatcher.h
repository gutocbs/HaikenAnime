#ifndef HAIKENANIME_MPVWINDOWWATCHER_H
#define HAIKENANIME_MPVWINDOWWATCHER_H

#include <QDateTime>
#include <QString>
#include <QStringList>

#include <functional>
#include <map>
#include <memory>

#include "../../../application/recognition/IPlaybackPlugin.h"
#include "IMpvTransport.h"

struct MpvWindowWatcherDependencies final {
    std::function<std::unique_ptr<IMpvTransport>()> transportFactory;
    std::function<void(int delayMs, std::function<void()>)> schedule;
    std::function<QDateTime()> clock;
    /// Pipes of the mpv windows open now, without the ones HaikenAnime started.
    std::function<QStringList()> listPipes;
    /// What a file is, as far as its path tells.
    std::function<EpisodeCandidate(const QString &path)> identify;
    /// Routine messages; optional.
    std::function<void(const QString &)> info;
};

/// Observes the mpv windows that HaikenAnime did not open, through the pipe that the installed script
/// makes each of them open. Every file played in a window is one session.
class MpvWindowWatcher final {
public:
    static constexpr int ScanIntervalMs = 3000;

    explicit MpvWindowWatcher(MpvWindowWatcherDependencies dependencies);
    ~MpvWindowWatcher();

    [[nodiscard]] bool IsRunning() const { return observer_ != nullptr; }
    /// Looks for windows until Stop(); does nothing when already running.
    void Start(IPlaybackObserver &observer);
    /// Ends every session and leaves the windows alone.
    void Stop();

private:
    struct Window;

    void Scan();
    void Connect(const QString &pipe);
    void OnConnected(Window &window);
    /// Asks which file is open; the answer starts its session.
    void QueryFile(Window &window);
    void OnFile(Window &window, const QString &path);
    void Close(Window &window);

    MpvWindowWatcherDependencies dependencies_;
    IPlaybackObserver *observer_ = nullptr;
    quint64 generation_ = 0;
    std::map<QString, std::unique_ptr<Window>> windows_;
};

#endif // HAIKENANIME_MPVWINDOWWATCHER_H
