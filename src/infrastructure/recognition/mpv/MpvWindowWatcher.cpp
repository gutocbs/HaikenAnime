#include "MpvWindowWatcher.h"

#include <QDir>
#include <QFileInfo>

#include <utility>

#include "MpvIpcClient.h"
#include "MpvSessionReporter.h"

struct MpvWindowWatcher::Window {
    QString pipe;
    std::unique_ptr<IMpvTransport> transport;
    std::unique_ptr<MpvIpcClient> client;
    /// Session of the open file; null while nothing recognizable is open.
    std::unique_ptr<MpvSessionReporter> reporter;
    /// Changes with every file, so an answer about a previous one is ignored.
    quint64 file = 0;
    /// Removed by the next search, because its own transport may be calling back now.
    bool closed = false;
};

MpvWindowWatcher::MpvWindowWatcher(MpvWindowWatcherDependencies dependencies)
    : dependencies_(std::move(dependencies)) {}

MpvWindowWatcher::~MpvWindowWatcher() {
    observer_ = nullptr;
    for (const auto &[pipe, window] : windows_) window->client->close();
}

void MpvWindowWatcher::Start(IPlaybackObserver &observer) {
    if (IsRunning()) return;
    observer_ = &observer;
    Scan();
}

void MpvWindowWatcher::Stop() {
    ++generation_;
    for (const auto &[pipe, window] : windows_) Close(*window);
    windows_.clear();
    observer_ = nullptr;
}

void MpvWindowWatcher::Scan() {
    std::erase_if(windows_, [](const auto &entry) { return entry.second->closed; });
    for (const auto &pipe : dependencies_.listPipes()) {
        if (!windows_.contains(pipe)) Connect(pipe);
    }
    dependencies_.schedule(ScanIntervalMs, [this, generation = generation_] {
        if (generation == generation_) Scan();
    });
}

void MpvWindowWatcher::Connect(const QString &pipe) {
    auto &window = *(windows_[pipe] = std::make_unique<Window>());
    window.pipe = pipe;
    window.transport = dependencies_.transportFactory();
    window.client = std::make_unique<MpvIpcClient>(
        *window.transport,
        MpvIpcCallbacks{
            .propertyChanged = [&window](const QString &name, const QJsonValue &data) {
                if (window.reporter) window.reporter->OnProperty(name, data);
            },
            .fileLoaded = [this, &window] { QueryFile(window); },
            .fileEnded = [&window](const QString &reason) {
                ++window.file;
                if (window.reporter) window.reporter->Finish(StopReasonForMpvEndFile(reason));
            },
            .shutdown = [this, &window] { Close(window); },
            .disconnected = [this, &window] { Close(window); },
        });
    window.client->connect(pipe, [this, &window](const bool connected) {
        if (connected) {
            OnConnected(window);
        } else {
            window.closed = true;
        }
    });
}

void MpvWindowWatcher::OnConnected(Window &window) {
    if (dependencies_.info) dependencies_.info(QStringLiteral("mpv window found: %1").arg(window.pipe));
    int observerId = 0;
    for (const auto *property : {"pause", "time-pos", "media-title", "duration"}) {
        window.client->observeProperty(++observerId, QString::fromLatin1(property));
    }
    QueryFile(window);
}

void MpvWindowWatcher::QueryFile(Window &window) {
    const auto file = ++window.file;
    window.client->getProperty(QStringLiteral("working-directory"), [this, &window, file](
                                                                         bool, const QJsonValue &folder, const QString &) {
        if (window.file != file) return;
        window.client->getProperty(QStringLiteral("path"), [this, &window, file, folder = folder.toString()](
                                                                bool, const QJsonValue &data, const QString &) {
            if (window.file != file) return;
            const auto path = data.toString();
            // Internet addresses are not local files.
            const bool isFile = !path.isEmpty() && !path.contains(QStringLiteral("://"));
            OnFile(window, isFile ? QDir::cleanPath(QDir(folder).absoluteFilePath(QDir::fromNativeSeparators(path)))
                                  : QString());
        });
    });
}

void MpvWindowWatcher::OnFile(Window &window, const QString &path) {
    const bool playing = window.reporter && !window.reporter->IsFinished();
    if (playing && IsSameMpvFile(path, window.reporter->Session().filePath)) return;
    if (playing) window.reporter->Finish(StopReason::Replaced);
    window.reporter.reset();
    if (path.isEmpty()) return;
    const auto candidate = dependencies_.identify(path);
    if (!candidate) {
        if (dependencies_.info) {
            dependencies_.info(QStringLiteral("mpv window ignored: %1 plays a file that is not a known anime")
                                   .arg(window.pipe));
        }
        return;
    }
    const auto name = QFileInfo(path).fileName();
    const auto file = window.file;
    window.reporter = std::make_unique<MpvSessionReporter>(
        MpvSessionReporter::Dependencies{.observer = [this] { return observer_; },
                                         .clock = dependencies_.clock,
                                         .info = dependencies_.info},
        PlaybackSession{.id = PlaybackSessionId::create(QStringLiteral("mpv"),
                                                        QStringLiteral("%1-%2").arg(window.pipe).arg(file)).value(),
                        .userId = QStringLiteral("local"),
                        .deviceId = QStringLiteral("local-mpv"),
                        .title = name,
                        .filePath = path,
                        .startedAt = dependencies_.clock(),
                        .details = {.sourceTitle = name}},
        *candidate);
    window.reporter->Start();
    // Changes reported before the session existed were dropped.
    for (const auto *property : {"media-title", "duration", "pause"}) {
        const auto key = QString::fromLatin1(property);
        window.client->getProperty(key, [&window, file, key](const bool succeeded, const QJsonValue &data, const QString &) {
            if (succeeded && window.file == file && window.reporter) window.reporter->OnProperty(key, data);
        });
    }
}

void MpvWindowWatcher::Close(Window &window) {
    if (window.closed) return;
    window.closed = true;
    ++window.file;
    if (window.reporter) window.reporter->Finish(StopReason::Closed);
    window.client->close();
}
