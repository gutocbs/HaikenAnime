#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "../../src/infrastructure/recognition/mpv/MpvWindowWatcher.h"

namespace {
const QDateTime Start(QDate(2026, 12, 26), QTime(20, 0), QTimeZone::UTC);
const auto First = QStringLiteral("haikenanime-mpv-window-1");
const auto Second = QStringLiteral("haikenanime-mpv-window-2");

/// One mpv window: answers get_property with its current properties.
struct FakeWindow {
    QJsonObject properties;
    bool refuse = false;
    /// Keeps the answers until Answer().
    bool hold = false;
    QList<QByteArray> held;
    int connections = 0;
    int closes = 0;
    std::function<void(const QByteArray &)> read;
    std::function<void()> disconnected;

    void Open(const QString &path) {
        properties.insert(QStringLiteral("path"), path);
        Event(R"({"event":"file-loaded"})");
    }
    void Event(const QByteArray &json) { if (read) read(json + '\n'); }
    void Answer() {
        for (const auto &line : std::exchange(held, {})) read(line);
    }
};

class FakeTransport final : public IMpvTransport {
public:
    explicit FakeTransport(QHash<QString, FakeWindow *> &windows) : windows_(windows) {}
    void open(const QString &pipe, std::function<void(bool)> completion) override {
        window_ = windows_.value(pipe);
        const bool accepted = window_ != nullptr && !window_->refuse;
        if (accepted) {
            ++window_->connections;
            window_->read = read_;
            window_->disconnected = disconnected_;
        }
        completion(accepted);
    }
    void write(const QByteArray &bytes) override {
        const auto message = QJsonDocument::fromJson(bytes).object();
        const auto command = message.value(QStringLiteral("command")).toArray();
        if (command.at(0) != QStringLiteral("get_property")) return;
        const auto data = window_->properties.value(command.at(1).toString());
        const auto reply = QJsonDocument(QJsonObject{{QStringLiteral("request_id"), message.value(QStringLiteral("request_id"))},
                                                     {QStringLiteral("error"), data.isUndefined() ? QStringLiteral("property unavailable")
                                                                                                  : QStringLiteral("success")},
                                                     {QStringLiteral("data"), data}}).toJson(QJsonDocument::Compact) + '\n';
        if (window_->hold) {
            window_->held.append(reply);
        } else {
            window_->read(reply);
        }
    }
    void close() override { if (window_) ++window_->closes; }
    void setReadHandler(std::function<void(const QByteArray &)> handler) override { read_ = std::move(handler); }
    void setDisconnectedHandler(std::function<void()> handler) override { disconnected_ = std::move(handler); }

private:
    QHash<QString, FakeWindow *> &windows_;
    FakeWindow *window_ = nullptr;
    std::function<void(const QByteArray &)> read_;
    std::function<void()> disconnected_;
};

/// Writes "start media", "update position state", "stop reason" per event.
class Recorder final : public IPlaybackObserver {
public:
    void onSessionStarted(const PlaybackSession &session, const EpisodeCandidate &candidate) override {
        sessions.append(session);
        events.append(QStringLiteral("start %1").arg(candidate.episode().value_or(0)));
    }
    void onSessionUpdated(const PlaybackSessionId &, const PlaybackSnapshot &snapshot) override { snapshots.append(snapshot); }
    void onSessionStopped(const PlaybackSessionId &id, const StopReason reason) override {
        stopped.append(id.key());
        events.append(QStringLiteral("stop %1").arg(static_cast<int>(reason)));
    }
    void onSessionDetailsChanged(const PlaybackSessionId &, const EpisodeDetails &value) override { details = value; }

    QStringList events;
    QStringList stopped;
    QList<PlaybackSession> sessions;
    QList<PlaybackSnapshot> snapshots;
    EpisodeDetails details;
};

QString Stop(const StopReason reason) {
    return QStringLiteral("stop %1").arg(static_cast<int>(reason));
}
}

class MpvWindowWatcherTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void openWindowBecomesASession();
    void windowOpenedLaterIsFound();
    void severalWindowsAreFollowed();
    void nextFileOfTheWindowIsAnotherSession();
    void sameFileOpenedAgainIsAnotherSession();
    void sameFileReportedTwiceIsOneSession();
    void relativePathUsesTheFolderOfTheWindow();
    void ignoredFiles_data();
    void ignoredFiles();
    void ignoredFileAfterAnEpisodeEndsTheSession();
    void lateAnswerAboutThePreviousFileIsHarmless();
    void closedWindowEndsTheSession();
    void refusedWindowIsTriedAgain();
    void stopEndsTheSessionsAndTheSearch();
    void startAgainFindsTheWindows();
    void logNeverNamesAFile();

private:
    MpvWindowWatcherDependencies Dependencies();
    /// Runs what is scheduled now, once.
    void Elapse();

    QHash<QString, FakeWindow *> windows;
    FakeWindow first;
    FakeWindow second;
    QStringList pipes;
    QStringList identified;
    QStringList log;
    QList<std::function<void()>> scheduled;
    Recorder recorder;
};

void MpvWindowWatcherTests::init() {
    first = {};
    second = {};
    for (auto *window : {&first, &second}) {
        window->properties = {{QStringLiteral("working-directory"), QStringLiteral("D:/Anime")},
                              {QStringLiteral("path"), QStringLiteral("D:/Anime/01.mkv")},
                              {QStringLiteral("media-title"), QStringLiteral("Title")},
                              {QStringLiteral("duration"), 1420.5},
                              {QStringLiteral("pause"), false}};
    }
    windows = {{First, &first}, {Second, &second}};
    pipes = {First};
    identified.clear();
    log.clear();
    scheduled.clear();
    recorder = Recorder();
}

MpvWindowWatcherDependencies MpvWindowWatcherTests::Dependencies() {
    return {.transportFactory = [this] { return std::make_unique<FakeTransport>(windows); },
            .schedule = [this](int, std::function<void()> work) { scheduled.append(std::move(work)); },
            .clock = [] { return ::Start; },
            .listPipes = [this] { return pipes; },
            .identify = [this](const QString &path) -> std::optional<EpisodeCandidate> {
                identified.append(path);
                bool isEpisode = false;
                const int episode = QFileInfo(path).completeBaseName().toInt(&isEpisode);
                return isEpisode ? EpisodeCandidate::create({}, 21, std::nullopt, episode, 1.0) : std::nullopt;
            },
            .info = [this](const QString &message) { log.append(message); }};
}

void MpvWindowWatcherTests::Elapse() {
    for (const auto &work : std::exchange(scheduled, {})) work();
}

void MpvWindowWatcherTests::openWindowBecomesASession() {
    first.properties.insert(QStringLiteral("pause"), true);
    MpvWindowWatcher watcher(Dependencies());

    watcher.Start(recorder);

    QCOMPARE(recorder.events, QStringList{QStringLiteral("start 1")});
    const auto session = recorder.sessions.first();
    QCOMPARE(session.id.pluginId(), QStringLiteral("mpv"));
    QCOMPARE(session.filePath, QStringLiteral("D:/Anime/01.mkv"));
    QCOMPARE(session.details.sourceTitle, QStringLiteral("01.mkv"));
    QCOMPARE(recorder.details.durationSeconds, std::optional(1420));
    QCOMPARE(recorder.snapshots.last().state, PlaybackState::Paused);

    first.Event(R"({"event":"property-change","id":2,"name":"time-pos","data":33.4})");
    QCOMPARE(recorder.snapshots.last().position, std::chrono::seconds(33));
}

void MpvWindowWatcherTests::windowOpenedLaterIsFound() {
    pipes.clear();
    MpvWindowWatcher watcher(Dependencies());
    watcher.Start(recorder);
    QVERIFY(recorder.events.isEmpty());

    pipes = {First};
    Elapse();
    Elapse();

    QCOMPARE(recorder.events, QStringList{QStringLiteral("start 1")});
    QCOMPARE(first.connections, 1);
}

void MpvWindowWatcherTests::severalWindowsAreFollowed() {
    pipes = {First, Second};
    second.properties.insert(QStringLiteral("path"), QStringLiteral("D:/Anime/02.mkv"));
    MpvWindowWatcher watcher(Dependencies());

    watcher.Start(recorder);
    second.Event(R"({"event":"end-file","reason":"eof"})");

    QCOMPARE(recorder.events, (QStringList{QStringLiteral("start 1"), QStringLiteral("start 2"), Stop(StopReason::Ended)}));
    QCOMPARE(recorder.stopped, QStringList{recorder.sessions.at(1).id.key()});
}

void MpvWindowWatcherTests::nextFileOfTheWindowIsAnotherSession() {
    MpvWindowWatcher watcher(Dependencies());
    watcher.Start(recorder);

    first.Event(R"({"event":"end-file","reason":"eof"})");
    first.Open(QStringLiteral("D:/Anime/02.mkv"));

    QCOMPARE(recorder.events, (QStringList{QStringLiteral("start 1"), Stop(StopReason::Ended), QStringLiteral("start 2")}));
    QVERIFY(recorder.sessions.at(0).id != recorder.sessions.at(1).id);
    QCOMPARE(first.connections, 1);
}

void MpvWindowWatcherTests::sameFileOpenedAgainIsAnotherSession() {
    MpvWindowWatcher watcher(Dependencies());
    watcher.Start(recorder);

    first.Event(R"({"event":"end-file","reason":"stop"})");
    first.Open(QStringLiteral("D:/Anime/01.mkv"));

    QCOMPARE(recorder.events, (QStringList{QStringLiteral("start 1"), Stop(StopReason::Closed), QStringLiteral("start 1")}));
}

void MpvWindowWatcherTests::sameFileReportedTwiceIsOneSession() {
    MpvWindowWatcher watcher(Dependencies());
    watcher.Start(recorder);

    // The connection happened while mpv was still loading the file.
    first.Event(R"({"event":"file-loaded"})");

    QCOMPARE(recorder.events, QStringList{QStringLiteral("start 1")});
}

void MpvWindowWatcherTests::relativePathUsesTheFolderOfTheWindow() {
    first.properties.insert(QStringLiteral("path"), QStringLiteral("season 1\\03.mkv"));
    MpvWindowWatcher watcher(Dependencies());

    watcher.Start(recorder);

    QCOMPARE(identified, QStringList{QStringLiteral("D:/Anime/season 1/03.mkv")});
}

void MpvWindowWatcherTests::ignoredFiles_data() {
    QTest::addColumn<QJsonValue>("path");
    QTest::addColumn<bool>("asked");
    QTest::newRow("personal video") << QJsonValue(QStringLiteral("D:/Videos/holiday.mp4")) << true;
    QTest::newRow("internet") << QJsonValue(QStringLiteral("https://example.com/01.mkv")) << false;
    QTest::newRow("nothing open") << QJsonValue(QJsonValue::Undefined) << false;
}

void MpvWindowWatcherTests::ignoredFiles() {
    QFETCH(QJsonValue, path);
    QFETCH(bool, asked);
    first.properties.insert(QStringLiteral("path"), path);
    MpvWindowWatcher watcher(Dependencies());

    watcher.Start(recorder);
    first.Event(R"({"event":"end-file","reason":"eof"})");

    QVERIFY(recorder.events.isEmpty());
    QCOMPARE(!identified.isEmpty(), asked);
}

void MpvWindowWatcherTests::ignoredFileAfterAnEpisodeEndsTheSession() {
    MpvWindowWatcher watcher(Dependencies());
    watcher.Start(recorder);

    first.Open(QStringLiteral("D:/Videos/holiday.mp4"));
    first.Event(R"({"event":"property-change","id":2,"name":"time-pos","data":900.0})");

    QCOMPARE(recorder.events, (QStringList{QStringLiteral("start 1"), Stop(StopReason::Replaced)}));
    QVERIFY(recorder.snapshots.last().position < std::chrono::seconds(900));
}

void MpvWindowWatcherTests::lateAnswerAboutThePreviousFileIsHarmless() {
    MpvWindowWatcher watcher(Dependencies());
    watcher.Start(recorder);
    first.hold = true;
    first.Open(QStringLiteral("D:/Anime/02.mkv"));
    first.Event(R"({"event":"end-file","reason":"redirect"})");
    first.Open(QStringLiteral("D:/Anime/03.mkv"));

    while (!first.held.isEmpty()) first.Answer();

    // The second file was gone before its answer arrived: only the last question counts.
    QCOMPARE(recorder.events.last(), QStringLiteral("start 3"));
    QVERIFY(!recorder.events.contains(QStringLiteral("start 2")));
}

void MpvWindowWatcherTests::closedWindowEndsTheSession() {
    MpvWindowWatcher watcher(Dependencies());
    watcher.Start(recorder);

    first.Event(R"({"event":"shutdown"})");
    first.disconnected();
    pipes.clear();
    Elapse();

    QCOMPARE(recorder.events, (QStringList{QStringLiteral("start 1"), Stop(StopReason::Closed)}));
    QCOMPARE(first.connections, 1);
}

void MpvWindowWatcherTests::refusedWindowIsTriedAgain() {
    first.refuse = true;
    MpvWindowWatcher watcher(Dependencies());
    watcher.Start(recorder);
    QVERIFY(recorder.events.isEmpty());

    first.refuse = false;
    Elapse();

    QCOMPARE(recorder.events, QStringList{QStringLiteral("start 1")});
}

void MpvWindowWatcherTests::stopEndsTheSessionsAndTheSearch() {
    MpvWindowWatcher watcher(Dependencies());
    watcher.Start(recorder);

    watcher.Stop();
    Elapse();

    QCOMPARE(recorder.events, (QStringList{QStringLiteral("start 1"), Stop(StopReason::Closed)}));
    QVERIFY(first.closes > 0);
    QCOMPARE(first.connections, 1);
    QVERIFY(scheduled.isEmpty());
}

void MpvWindowWatcherTests::startAgainFindsTheWindows() {
    MpvWindowWatcher watcher(Dependencies());
    watcher.Start(recorder);
    watcher.Start(recorder);
    watcher.Stop();
    watcher.Start(recorder);
    Elapse();

    QCOMPARE(first.connections, 2);
    // Only the search of the last Start goes on.
    QCOMPARE(scheduled.size(), 1);
}

void MpvWindowWatcherTests::logNeverNamesAFile() {
    first.properties.insert(QStringLiteral("path"), QStringLiteral("D:/Videos/holiday.mp4"));
    MpvWindowWatcher watcher(Dependencies());

    watcher.Start(recorder);

    QVERIFY(!log.isEmpty());
    QVERIFY2(!log.join(QLatin1Char('\n')).contains(QStringLiteral("holiday")), qPrintable(log.join(QLatin1Char('\n'))));
}

QTEST_GUILESS_MAIN(MpvWindowWatcherTests)
#include "MpvWindowWatcherTests.moc"
