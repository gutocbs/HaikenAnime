#include <QQmlContext>
#include <QQmlEngine>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTranslator>
#include <QtTest>

#include "../../src/app/AniListOAuthCallbackReceiver.h"
#include "../../src/app/ApplicationComposition.h"
#include "../../src/app/ApplicationShutdown.h"
#include "../../src/app/PresentationComposition.h"
#include "../../src/application/recognition/RecognitionHistoryService.h"
#include "../../src/domain/recognition/EpisodeCandidate.h"
#include "../../src/domain/recognition/PlaybackSession.h"

namespace {
ApplicationCompositionOptions OptionsFor(const QTemporaryDir &directory) {
    ApplicationCompositionOptions options;
    options.databasePath = directory.filePath(QStringLiteral("library.sqlite"));
    return options;
}

QString ReceiverName() {
    return QStringLiteral("HaikenAnime.PresentationCompositionTests.%1").arg(QCoreApplication::applicationPid());
}
}

/// Characterizes the wiring that main.cpp used to own: controllers react to the application services.
class PresentationCompositionTests final : public QObject {
    Q_OBJECT

private slots:
    void languageIsInstalledBeforeThePluginsAreCreated();
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        // The real composition removes the window script: never from the mpv of this computer.
        qputenv("MPV_HOME", QDir::temp().filePath(QStringLiteral("haikenanime-test-mpv")).toUtf8());
    }
    void homeSortChangeIsStoredInTheUserPreferences();
    void completedUserListSynchronizationReloadsTheHome();
    void manualHomeEditsAreRecordedInTheHistory();
    void nowWatchingRefreshesWhenAHomeCoverBecomesAvailable();
    void nowWatchingShowsTheCoverOfAMediaHiddenByTheHomeFilter();
    void nowWatchingLoadFailureInvalidatesTheCachedCover();
    void exposesEveryControllerUnderItsQmlName();
    void shutdownStopsTheServicesOnlyOnce();
};

void PresentationCompositionTests::homeSortChangeIsStoredInTheUserPreferences() {
    QTemporaryDir directory;
    auto context = createApplicationContext(OptionsFor(directory));
    QVERIFY2(context.isReady(), qPrintable(context.initializationError));
    AniListOAuthCallbackReceiver receiver(ReceiverName());
    QObject lifetime;
    const auto presentation = CreatePresentationContext(context, receiver, lifetime);

    presentation->home->SetSort(QStringLiteral("title_desc"));

    QCOMPARE(context.userPreferences.homeSortKey, QStringLiteral("title_desc"));
    UserPreferences stored;
    bool found = false;
    QString error;
    QVERIFY2(context.userPreferencesRepository->read(stored, found, error), qPrintable(error));
    QVERIFY(found);
    QCOMPARE(stored.homeSortKey, QStringLiteral("title_desc"));
}

void PresentationCompositionTests::completedUserListSynchronizationReloadsTheHome() {
    QTemporaryDir directory;
    auto context = createApplicationContext(OptionsFor(directory));
    QVERIFY2(context.isReady(), qPrintable(context.initializationError));
    AniListOAuthCallbackReceiver receiver(ReceiverName());
    QObject lifetime;
    const auto presentation = CreatePresentationContext(context, receiver, lifetime);
    presentation->home->Reload();
    QCOMPARE(presentation->home->mediaCount(), 0);

    Media media;
    media.Id = 7;
    media.Name = QStringLiteral("Frieren");
    media.ListStatus = UserListStatus::Current;
    QString error;
    QVERIFY2(context.mediaRepository->upsert({media}, error), qPrintable(error));
    emit context.adaptiveSync->BackgroundTaskCompleted(SyncPartition::UserList);

    QCOMPARE(presentation->home->mediaCount(), 1);
}

void PresentationCompositionTests::manualHomeEditsAreRecordedInTheHistory() {
    // Arrange
    QTemporaryDir directory;
    auto context = createApplicationContext(OptionsFor(directory));
    QVERIFY2(context.isReady(), qPrintable(context.initializationError));
    QVERIFY(context.recognition && context.recognition->history);
    AniListOAuthCallbackReceiver receiver(ReceiverName());
    QObject lifetime;
    const auto presentation = CreatePresentationContext(context, receiver, lifetime);
    Media media;
    media.Id = 7;
    media.Name = QStringLiteral("Frieren");
    media.Type = MediaType::Anime;
    media.ListStatus = UserListStatus::Current;
    media.ConsumedChapters = 3;
    QString error;
    QVERIFY2(context.mediaRepository->upsert({media}, error), qPrintable(error));
    presentation->home->Reload();
    presentation->home->SelectMedia(media.Id);
    QVERIFY(presentation->home->hasSelection());

    // Act
    QVERIFY(presentation->home->SaveSelectedMediaFromEditor(5, QStringLiteral("current"), 0.0, QString(), {}));
    QVERIFY(presentation->home->RemoveSelectedMedia());

    // Assert
    auto &history = *context.recognition->history;
    QList<RecognitionRecord> watched;
    QVERIFY2(history.findAwaitingSync(media.Id, 5, watched, error), qPrintable(error));
    QCOMPARE(watched.size(), 1);
    QCOMPARE(watched.first().sessionId().pluginId(), ManualPluginId);
    QList<RecognitionRecord> removals;
    QVERIFY2(history.findAwaitingRemovalSync(media.Id, removals, error), qPrintable(error));
    QCOMPARE(removals.size(), 1);
}

void PresentationCompositionTests::nowWatchingRefreshesWhenAHomeCoverBecomesAvailable() {
    QTemporaryDir directory;
    auto context = createApplicationContext(OptionsFor(directory));
    QVERIFY2(context.isReady(), qPrintable(context.initializationError));
    QVERIFY(context.recognition && context.recognition->recognition);
    AniListOAuthCallbackReceiver receiver(ReceiverName());
    QObject lifetime;
    const auto presentation = CreatePresentationContext(context, receiver, lifetime);

    Media media;
    media.Id = 7;
    media.Name = QStringLiteral("Frieren");
    media.Type = MediaType::Anime;
    media.ListStatus = UserListStatus::Current;
    media.CoverLargeUrl = QStringLiteral("https://img/frieren.jpg");
    QString error;
    QVERIFY2(context.mediaRepository->upsert({media}, error), qPrintable(error));
    presentation->home->Reload();

    const auto sessionId = PlaybackSessionId::create(QStringLiteral("plex"), QStringLiteral("cover-late"));
    QVERIFY(sessionId.has_value());
    const auto candidate = EpisodeCandidate::create(QStringLiteral("Frieren"), 7, 1, 1, 1.0);
    QVERIFY(candidate.has_value());
    const PlaybackSession session{.id = *sessionId,
                                  .userId = QStringLiteral("user"),
                                  .deviceId = QStringLiteral("device"),
                                  .startedAt = QDateTime::currentDateTimeUtc()};

    context.recognition->recognition->activeSessions().start(session, *candidate);
    presentation->nowWatching->Refresh();
    QVERIFY(!presentation->nowWatching->current().contains(QStringLiteral("coverUrl")));

    emit context.coverCoordinator->CoverAvailable(7, QStringLiteral("C:/covers/frieren.jpg"));

    QCOMPARE(presentation->nowWatching->current().value(QStringLiteral("coverUrl")).toString(),
             QStringLiteral("file:///C:/covers/frieren.jpg"));
}

void PresentationCompositionTests::nowWatchingShowsTheCoverOfAMediaHiddenByTheHomeFilter() {
    QTemporaryDir directory;
    auto context = createApplicationContext(OptionsFor(directory));
    QVERIFY2(context.isReady(), qPrintable(context.initializationError));
    QVERIFY(context.recognition && context.recognition->recognition);
    AniListOAuthCallbackReceiver receiver(ReceiverName());
    QObject lifetime;
    const auto presentation = CreatePresentationContext(context, receiver, lifetime);

    Media media;
    media.Id = 8;
    media.Name = QStringLiteral("Grand Blue");
    media.Type = MediaType::Anime;
    media.ListStatus = UserListStatus::Planning;
    media.CoverLargeUrl = QStringLiteral("https://img/grand-blue.jpg");
    QString error;
    QVERIFY2(context.mediaRepository->upsert({media}, error), qPrintable(error));
    presentation->home->Reload();
    QCOMPARE(presentation->home->fullMediaModel()->rowCount(), 0);

    const auto sessionId = PlaybackSessionId::create(QStringLiteral("crunchyroll"), QStringLiteral("hidden"));
    const auto candidate = EpisodeCandidate::create(QStringLiteral("Grand Blue"), 8, 1, 1, 1.0);
    QVERIFY(sessionId && candidate);
    context.recognition->recognition->activeSessions().start(
        {.id = *sessionId, .startedAt = QDateTime::currentDateTimeUtc()}, *candidate);
    presentation->nowWatching->Refresh();
    QCOMPARE(presentation->nowWatching->current().value(QStringLiteral("source")).toString(), QStringLiteral("Crunchyroll"));

    emit context.coverCoordinator->CoverAvailable(8, QStringLiteral("C:/covers/grand-blue.jpg"));

    QCOMPARE(presentation->nowWatching->current().value(QStringLiteral("coverUrl")).toString(),
             QStringLiteral("file:///C:/covers/grand-blue.jpg"));
}

void PresentationCompositionTests::nowWatchingLoadFailureInvalidatesTheCachedCover() {
    QTemporaryDir directory;
    auto context = createApplicationContext(OptionsFor(directory));
    QVERIFY2(context.isReady(), qPrintable(context.initializationError));
    QVERIFY(context.recognition && context.recognition->recognition);
    AniListOAuthCallbackReceiver receiver(ReceiverName());
    QObject lifetime;
    const auto presentation = CreatePresentationContext(context, receiver, lifetime);

    Media media;
    media.Id = 7;
    media.Name = QStringLiteral("Frieren");
    media.Type = MediaType::Anime;
    media.ListStatus = UserListStatus::Current;
    media.CoverLargeUrl = QStringLiteral("https://img/frieren.jpg");
    QString error;
    QVERIFY2(context.mediaRepository->upsert({media}, error), qPrintable(error));
    presentation->home->Reload();
    emit context.coverCoordinator->CoverAvailable(7, QStringLiteral("C:/covers/frieren.jpg"));
    QVERIFY(!presentation->home->fullMediaModel()->CoverSource(7).isEmpty());

    presentation->nowWatching->ReportCoverLoadFailure(7);

    QVERIFY(presentation->home->fullMediaModel()->CoverSource(7).isEmpty());
}

void PresentationCompositionTests::languageIsInstalledBeforeThePluginsAreCreated() {
    class Marker final : public QTranslator {
    public:
        [[nodiscard]] bool isEmpty() const override { return false; }
        [[nodiscard]] QString translate(const char *, const char *text, const char *, int) const override {
            return QStringLiteral("translated ") + QString::fromUtf8(text);
        }
    } marker;
    QTemporaryDir directory;
    auto options = OptionsFor(directory);
    QStringList languages;
    options.preferencesLoaded = [&](const UserPreferences &preferences) {
        languages.append(preferences.languageKey);
        QCoreApplication::installTranslator(&marker);
    };

    auto context = createApplicationContext(options);
    QCoreApplication::removeTranslator(&marker);

    QVERIFY2(context.isReady(), qPrintable(context.initializationError));
    QCOMPARE(languages, QStringList{context.userPreferences.languageKey});
    for (const auto &schema : context.recognition->settings->schemas()) {
        for (const auto &field : schema.fields) {
            QVERIFY2(field.label.startsWith(QStringLiteral("translated ")), qPrintable(field.label));
        }
    }
}

void PresentationCompositionTests::exposesEveryControllerUnderItsQmlName() {
    QTemporaryDir directory;
    auto context = createApplicationContext(OptionsFor(directory));
    QVERIFY2(context.isReady(), qPrintable(context.initializationError));
    AniListOAuthCallbackReceiver receiver(ReceiverName());
    QObject lifetime;
    const auto presentation = CreatePresentationContext(context, receiver, lifetime);
    QQmlEngine engine;

    ExposeToQml(*presentation, *engine.rootContext());

    const auto exposed = [&engine](const char *name) {
        return engine.rootContext()->contextProperty(QString::fromLatin1(name)).value<QObject *>();
    };
    QCOMPARE(exposed("homeController"), presentation->home.get());
    QCOMPARE(exposed("settingsController"), presentation->settings.get());
    QCOMPARE(exposed("synchronizationStatus"), presentation->synchronizationStatus.get());
    QCOMPARE(exposed("seasonalCatalogController"), presentation->seasonalCatalog.get());
    QCOMPARE(exposed("pluginSettingsController"), presentation->pluginSettings.get());
    QCOMPARE(exposed("recognitionController"), presentation->recognition.get());
    QCOMPARE(exposed("nowWatchingController"), presentation->nowWatching.get());
    QVERIFY(presentation->nowWatching);
}

void PresentationCompositionTests::shutdownStopsTheServicesOnlyOnce() {
    QTemporaryDir directory;
    auto context = createApplicationContext(OptionsFor(directory));
    QVERIFY2(context.isReady(), qPrintable(context.initializationError));

    ShutdownApplication(context);
    QVERIFY(context.servicesShutdown);
    ShutdownApplication(context);

    QVERIFY(context.servicesShutdown);
    QVERIFY(context.adaptiveSync->isStopped());
}

QTEST_MAIN(PresentationCompositionTests)
#include "PresentationCompositionTests.moc"
