#include <QtTest>

#include "../../src/application/recognition/EpisodeRecognitionService.h"
#include "../../src/presentation/recognition/EpisodeRecognitionController.h"
#include "RecognitionTestSupport.h"

namespace {
const QDateTime Start(QDate(2026, 10, 17), QTime(20, 0), QTimeZone::UTC);

class MemoryHistory final : public IRecognitionHistoryRepository {
public:
    bool insert(RecognitionRecord &record, QString &error) override {
        error.clear();
        for (const auto &stored : records) {
            if (stored.deduplicationKey() == record.deduplicationKey()) return false;
        }
        record.assignId(records.size() + 1);
        records.append(record);
        return true;
    }
    bool update(const RecognitionRecord &record, QString &error) override {
        error.clear();
        for (auto &stored : records) {
            if (stored.id() == record.id()) stored = record;
        }
        return true;
    }
    bool find(const RecognitionHistoryQuery &query, QList<RecognitionRecord> &found, QString &error) override {
        error.clear();
        found.clear();
        for (auto record = records.crbegin(); record != records.crend(); ++record) {
            if (query.recordId && record->id() != *query.recordId) continue;
            if (!query.deduplicationKey.isEmpty() && record->deduplicationKey() != query.deduplicationKey) continue;
            if (query.beforeId && record->id() >= *query.beforeId) continue;
            if (found.size() >= query.limit) break;
            found.append(*record);
        }
        return true;
    }
    bool hasQueuedProgress(const QueuedProgress &, bool &found, QString &error) override {
        error.clear();
        found = true;
        return true;
    }
    bool remove(const qint64 recordId, const std::optional<QueuedProgress> &, QString &error) override {
        error.clear();
        return records.removeIf([recordId](const RecognitionRecord &record) { return record.id() == recordId; }) > 0;
    }
    QList<RecognitionRecord> records;
};

class RecordingProgress final : public IRecognitionProgressWriter {
public:
    bool apply(const Media &, const Media &updated, QString &) override {
        applied.append(updated.ConsumedChapters);
        return true;
    }
    QList<int> applied;
};

class FakeLibrary final : public IMediaReader {
public:
    bool readAll(QList<Media> &media, QString &error) override {
        error.clear();
        media = items;
        return true;
    }
    QList<Media> items;
};

Media entry(const int id, const QString &name, const int consumed) {
    Media media;
    media.Id = id;
    media.Name = name;
    media.ConsumedChapters = consumed;
    media.ListStatus = UserListStatus::Current;
    return media;
}

PlaybackSession session(const QString &key) {
    return {.id = PlaybackSessionId::create(QStringLiteral("plex"), key).value(), .userId = QStringLiteral("1"),
            .deviceId = QStringLiteral("tv"), .startedAt = Start};
}
}

class EpisodeRecognitionControllerTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void reloadListsNewestFirstWithLibraryTitles();
    void loadMorePagesWithCursor();
    void modelExposesStatusAndCorrectability();
    void removeDeletesRowFromTheList();
    void removeUnknownRecordShowsError();
    void rowsTellSpecialsAndSingleEpisodesApart();
    void rowsShowTheNameOfThePlugin();

private:
    void addUncertain(const QString &key, int episode);

    MemoryHistory repository;
    RecordingProgress progress;
    FakeLibrary library;
    std::unique_ptr<RecognitionHistoryService> history;
    std::unique_ptr<LibraryProgressReader> reader;
    std::unique_ptr<ProgressDecisionService> decisions;
};

void EpisodeRecognitionControllerTests::init() {
    repository = MemoryHistory();
    progress = RecordingProgress();
    library = FakeLibrary();
    library.items = {entry(21, QStringLiteral("One Piece"), 5), entry(30, QStringLiteral("Frieren"), 0)};
    history = std::make_unique<RecognitionHistoryService>(repository, progress, [] { return Start; });
    reader = std::make_unique<LibraryProgressReader>(library);
    decisions = std::make_unique<ProgressDecisionService>(*reader, RecognitionPolicy());
}

void EpisodeRecognitionControllerTests::addUncertain(const QString &key, const int episode) {
    QString error;
    const auto candidate = EpisodeCandidate::create(QStringLiteral("Unknown"), std::nullopt, 1, episode, 0.4).value();
    QVERIFY(history->record(session(key), candidate,
                            {.kind = ProgressDecisionKind::Uncertain, .reason = QStringLiteral("low-confidence")}, error));
}

void EpisodeRecognitionControllerTests::reloadListsNewestFirstWithLibraryTitles() {
    QString error;
    const auto known = EpisodeCandidate::create(QStringLiteral("One Piece"), 21, 1, 6, 1.0).value();
    QVERIFY(history->record(session(QStringLiteral("a")), known, decisions->evaluate(known), error));
    addUncertain(QStringLiteral("b"), 2);
    EpisodeRecognitionController controller(*history, library);

    controller.Reload();

    auto &model = controller.model();
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.data(model.index(0), RecognitionListModel::TitleRole).toString(), QStringLiteral("Unknown"));
    QCOMPARE(model.data(model.index(1), RecognitionListModel::TitleRole).toString(), QStringLiteral("One Piece"));
    QCOMPARE(model.data(model.index(1), RecognitionListModel::StatusRole).toString(), QStringLiteral("marked-watched"));
    QVERIFY(!controller.hasMore());
}

void EpisodeRecognitionControllerTests::loadMorePagesWithCursor() {
    for (int index = 1; index <= EpisodeRecognitionController::PageSize + 10; ++index) {
        addUncertain(QStringLiteral("s%1").arg(index), 1);
    }
    EpisodeRecognitionController controller(*history, library);

    controller.Reload();
    QCOMPARE(controller.model().rowCount(), EpisodeRecognitionController::PageSize);
    QVERIFY(controller.hasMore());
    controller.LoadMore();

    QCOMPARE(controller.model().rowCount(), EpisodeRecognitionController::PageSize + 10);
    QVERIFY(!controller.hasMore());
}

void EpisodeRecognitionControllerTests::modelExposesStatusAndCorrectability() {
    addUncertain(QStringLiteral("a"), 2);
    EpisodeRecognitionController controller(*history, library);
    controller.Reload();
    auto &model = controller.model();
    const auto index = model.index(0);

    QCOMPARE(model.data(index, RecognitionListModel::StatusRole).toString(), QStringLiteral("uncertain"));
    QCOMPARE(model.data(index, RecognitionListModel::DiagnosticRole).toString(), QStringLiteral("low-confidence"));
    QCOMPARE(model.data(index, RecognitionListModel::EpisodeRole).toInt(), 2);
    QCOMPARE(model.data(index, RecognitionListModel::PluginRole).toString(), QStringLiteral("plex"));
    QCOMPARE(model.data(index, RecognitionListModel::SyncStateRole).toString(), QStringLiteral("not-required"));
    QVERIFY(model.data(index, RecognitionListModel::CorrectableRole).toBool());
    QVERIFY(model.roleNames().values().contains("statusKey"));
}

void EpisodeRecognitionControllerTests::removeDeletesRowFromTheList() {
    addUncertain(QStringLiteral("a"), 2);
    addUncertain(QStringLiteral("b"), 3);
    EpisodeRecognitionController controller(*history, library);
    controller.Reload();
    const auto recordId = controller.model().data(controller.model().index(0), RecognitionListModel::RecordIdRole).toLongLong();

    QVERIFY(controller.Remove(recordId));

    QCOMPARE(controller.model().rowCount(), 1);
    QCOMPARE(repository.records.size(), 1);
    QVERIFY(controller.errorMessage().isEmpty());
}

void EpisodeRecognitionControllerTests::removeUnknownRecordShowsError() {
    EpisodeRecognitionController controller(*history, library);

    QVERIFY(!controller.Remove(99));

    QVERIFY(!controller.errorMessage().isEmpty());
}

void EpisodeRecognitionControllerTests::rowsTellSpecialsAndSingleEpisodesApart() {
    auto film = entry(40, QStringLiteral("Film"), 0);
    film.Type = MediaType::Anime;
    film.TotalChapters = 1;
    library.items.append(film);
    QString error;
    const auto record = [this, &error](const QString &key, const EpisodeCandidateData &data) {
        return history->record(session(key), EpisodeCandidate::create(data).value(),
                               {.kind = ProgressDecisionKind::AlreadyWatched}, error).has_value();
    };
    QVERIFY(record(QStringLiteral("a"), {.title = QStringLiteral("Film"), .mediaId = 40, .episode = 1, .confidence = 1}));
    QVERIFY(record(QStringLiteral("b"), {.title = QStringLiteral("One Piece"), .mediaId = 21,
                                         .specialLabel = QStringLiteral("13.5"), .confidence = 1}));
    EpisodeRecognitionController controller(*history, library);

    controller.Reload();

    const auto value = [&controller](const int row, const RecognitionListModel::Role role) {
        return controller.model().data(controller.model().index(row), role);
    };
    QVERIFY(!value(0, RecognitionListModel::EpisodeRole).isValid());
    QCOMPARE(value(0, RecognitionListModel::SpecialLabelRole).toString(), QStringLiteral("13.5"));
    QCOMPARE(value(0, RecognitionListModel::SingleEpisodeRole).toBool(), false);
    QCOMPARE(value(1, RecognitionListModel::EpisodeRole).toInt(), 1);
    QCOMPARE(value(1, RecognitionListModel::SingleEpisodeRole).toBool(), true);
}

void EpisodeRecognitionControllerTests::rowsShowTheNameOfThePlugin() {
    addUncertain(QStringLiteral("a"), 2);
    EpisodeRecognitionController controller(*history, library);
    controller.Reload();
    auto &model = controller.model();
    // Without a known name the row shows the id as recorded.
    QCOMPARE(model.data(model.index(0), RecognitionListModel::PluginNameRole).toString(), QStringLiteral("plex"));

    controller.SetPluginNames([](const QString &id) { return QStringLiteral("Name of ") + id; });

    QCOMPARE(model.data(model.index(0), RecognitionListModel::PluginNameRole).toString(), QStringLiteral("Name of plex"));
    QCOMPARE(model.data(model.index(0), RecognitionListModel::PluginRole).toString(), QStringLiteral("plex"));
    QVERIFY(model.roleNames().values().contains("pluginName"));
}

QTEST_MAIN(EpisodeRecognitionControllerTests)
#include "EpisodeRecognitionControllerTests.moc"
