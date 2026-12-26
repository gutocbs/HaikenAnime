#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlPropertyMap>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

#include "../../src/app/SeasonalCatalogCoordinator.h"
#include "../../src/application/catalog/ISeasonalCatalogDataSource.h"
#include "../../src/application/configuration/IUserPreferencesRepository.h"
#include "../../src/application/media/IMediaReader.h"
#include "../../src/presentation/home/HomeScreenController.h"
#include "../../src/presentation/recognition/RecognitionListModel.h"
#include "../../src/presentation/seasonal/SeasonalCatalogController.h"
#include "../../src/presentation/settings/SettingsController.h"
#include "../../src/presentation/sync/SynchronizationStatusController.h"

namespace {
Media SampleMedia() {
    Media media;
    media.Id = 1;
    media.Name = QStringLiteral("Frieren");
    media.Type = MediaType::Anime;
    media.Status = MediaStatus::Releasing;
    media.ListStatus = UserListStatus::Current;
    media.TotalChapters = 28;
    media.ConsumedChapters = 3;
    media.PersonalScore = 9;
    media.Synopsis = QStringLiteral("A mage outlives her party.");
    return media;
}

class LibraryReader final : public IMediaReader {
public:
    bool readAll(QList<Media> &media, QString &error) override {
        error.clear();
        media = {SampleMedia()};
        return true;
    }
};

class SeasonPageSource final : public ISeasonalCatalogDataSource {
public:
    bool Fetch(const SeasonalCatalogRequest &request, MediaPage &result, QString &error) override {
        error.clear();
        result = {.media = {SampleMedia()}, .hasNextPage = false, .currentPage = request.page, .totalPages = 1};
        return true;
    }
};

class PreferencesRepository final : public IUserPreferencesRepository {
public:
    bool read(UserPreferences &, bool &found, QString &error) override {
        found = false;
        error.clear();
        return true;
    }
    bool replace(const UserPreferences &, QString &error) override {
        error.clear();
        return true;
    }
};

QUrl ScreenUrl(const QString &name) {
    return QUrl::fromLocalFile(QStringLiteral(HAIKENANIME_TEST_SOURCE_DIR "/resources/qml/") + name);
}
}

/// The history screen needs only the rows; the real controller also needs a repository.
class HistoryController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *records MEMBER records_ CONSTANT)
    Q_PROPERTY(bool hasMore MEMBER hasMore_ CONSTANT)
    Q_PROPERTY(QString errorMessage MEMBER errorMessage_ CONSTANT)

public:
    explicit HistoryController(RecognitionListModel &model) : records_(&model) {}
    Q_INVOKABLE void Reload() {}

private:
    QObject *records_;
    bool hasMore_ = false;
    QString errorMessage_;
};

/// Loads each screen with its real controller over fakes. Any QML warning (broken binding, unknown property,
/// ReferenceError) carries a ".qml:<line>" location and fails the test.
class QmlScreensLoadTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void homeLoadsWithoutQmlWarnings();
    void seasonalCatalogLoadsWithoutQmlWarnings();
    void settingsLoadsWithoutQmlWarnings();
    void settingsOpensTheLogsFolderFromTheSidebarOfEveryCategory();
    void nowWatchingDescribesMoviesAndSpecials_data();
    void nowWatchingDescribesMoviesAndSpecials();
    void historyDescribesMoviesAndSpecials();
    void percentFieldAcceptsZeroToOneHundred();

private:
    static void Load(QQmlEngine &engine, const QString &screen);
    /// Shows the screen in an offscreen window, so lists create their rows.
    static std::unique_ptr<QQuickWindow> Show(QQmlEngine &engine, const QString &screen);
    static QStringList VisibleTexts(const QQuickWindow &window);
};

void QmlScreensLoadTests::init() {
    QTest::failOnWarning(QRegularExpression(QStringLiteral(R"(\.qml:\d+)")));
}

void QmlScreensLoadTests::Load(QQmlEngine &engine, const QString &screen) {
    QQmlComponent component(&engine, ScreenUrl(screen));
    const std::unique_ptr<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    QCoreApplication::processEvents();
}

std::unique_ptr<QQuickWindow> QmlScreensLoadTests::Show(QQmlEngine &engine, const QString &screen) {
    QQmlComponent component(&engine, ScreenUrl(screen));
    auto *item = qobject_cast<QQuickItem *>(component.create());
    if (item == nullptr) {
        qWarning() << component.errorString();
        return nullptr;
    }
    auto window = std::make_unique<QQuickWindow>();
    window->resize(1280, 800);
    item->setParent(window->contentItem());
    item->setParentItem(window->contentItem());
    item->setSize(window->size());
    window->show();
    return QTest::qWaitForWindowExposed(window.get()) ? std::move(window) : nullptr;
}

QStringList QmlScreensLoadTests::VisibleTexts(const QQuickWindow &window) {
    QStringList texts;
    QList<QQuickItem *> pending{window.contentItem()};
    while (!pending.isEmpty()) {
        const auto *item = pending.takeFirst();
        if (!item->isVisible()) continue;
        const auto text = item->property("text");
        if (text.isValid() && !text.toString().isEmpty()) texts.append(text.toString());
        pending.append(item->childItems());
    }
    return texts;
}

void QmlScreensLoadTests::homeLoadsWithoutQmlWarnings() {
    LibraryReader reader;
    HomeScreenController home(reader);
    home.Reload();
    home.SelectMedia(1);
    SynchronizationStatusController status;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("homeController"), &home);
    engine.rootContext()->setContextProperty(QStringLiteral("synchronizationStatus"), &status);
    engine.rootContext()->setContextProperty(QStringLiteral("nowWatchingController"), nullptr);

    Load(engine, QStringLiteral("Home.qml"));
}

void QmlScreensLoadTests::seasonalCatalogLoadsWithoutQmlWarnings() {
    SeasonPageSource source;
    SeasonalCatalogCoordinator coordinator(source, kSeasonalCatalogMaximumPageSize, nullptr, {},
                                           [] { return qint64{0}; }, [](qint64) {});
    SeasonalCatalogController seasonal(&coordinator);
    seasonal.SetYear(2023);
    seasonal.SetSeason(QStringLiteral("FALL"));
    seasonal.SelectMedia(1);
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("seasonalCatalogController"), &seasonal);

    Load(engine, QStringLiteral("SeasonalCatalogScreen.qml"));
}

void QmlScreensLoadTests::settingsLoadsWithoutQmlWarnings() {
    PreferencesRepository repository;
    UserPreferences preferences;
    preferences.libraryRoots = {QStringLiteral("D:/Anime")};
    SettingsController settings(&repository, preferences);
    SynchronizationStatusController status;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("settingsController"), &settings);
    engine.rootContext()->setContextProperty(QStringLiteral("synchronizationStatus"), &status);
    // Recognition could not start: the screen hides plugins and history instead of failing.
    engine.rootContext()->setContextProperty(QStringLiteral("pluginSettingsController"), nullptr);
    engine.rootContext()->setContextProperty(QStringLiteral("recognitionController"), nullptr);

    Load(engine, QStringLiteral("SettingsScreen.qml"));
}

void QmlScreensLoadTests::settingsOpensTheLogsFolderFromTheSidebarOfEveryCategory() {
    PreferencesRepository repository;
    SettingsController settings(&repository, UserPreferences{});
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    QUrl openedUrl;
    settings.SetLogsFolder(logs.path(), [&openedUrl](const QUrl &url) {
        openedUrl = url;
        return true;
    });
    SynchronizationStatusController status;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("settingsController"), &settings);
    engine.rootContext()->setContextProperty(QStringLiteral("synchronizationStatus"), &status);
    engine.rootContext()->setContextProperty(QStringLiteral("pluginSettingsController"), nullptr);
    engine.rootContext()->setContextProperty(QStringLiteral("recognitionController"), nullptr);
    QQmlComponent component(&engine, ScreenUrl(QStringLiteral("SettingsScreen.qml")));
    const std::unique_ptr<QObject> screen(component.create());
    QVERIFY2(screen, qPrintable(component.errorString()));

    // The screen opens on the overview, so a visible button there lives outside any category.
    QCOMPARE(screen->property("activeSection").toString(), QStringLiteral("overview"));
    auto *button = screen->findChild<QObject *>(QStringLiteral("openLogsFolderButton"));
    QVERIFY(button);
    QVERIFY(button->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(button, "clicked"));

    QCOMPARE(openedUrl, QUrl::fromLocalFile(logs.path()));
}

void QmlScreensLoadTests::nowWatchingDescribesMoviesAndSpecials_data() {
    QTest::addColumn<QVariantMap>("item");
    QTest::addColumn<QString>("expected");
    const QString work = QStringLiteral("Frieren");
    const QString own = QStringLiteral("Recap");

    QTest::newRow("single episode") << QVariantMap{{"animeTitle", work}, {"singleEpisode", true}, {"episode", 1},
                                                   {"season", 1}, {"episodeTitle", own}}
                                    << QStringLiteral("Episódio único — Recap");
    QTest::newRow("single episode, same title") << QVariantMap{{"animeTitle", work}, {"singleEpisode", true},
                                                               {"episode", 1}, {"episodeTitle", work}}
                                                << QStringLiteral("Episódio único");
    QTest::newRow("numbered special") << QVariantMap{{"animeTitle", work}, {"specialLabel", "13.5"}, {"episodeTitle", own}}
                                      << QStringLiteral("Especial 13.5 — Recap");
    QTest::newRow("special without number") << QVariantMap{{"animeTitle", work}, {"episodeTitle", own}}
                                            << QStringLiteral("Especial — Recap");
    QTest::newRow("unknown movie") << QVariantMap{{"sourceTitle", work}, {"movie", true}, {"episodeTitle", own}}
                                   << QStringLiteral("Filme — Recap");
    QTest::newRow("unknown movie, same title") << QVariantMap{{"sourceTitle", work}, {"movie", true}, {"episodeTitle", work}}
                                               << QStringLiteral("Filme");
    QTest::newRow("episode") << QVariantMap{{"animeTitle", work}, {"season", 1}, {"episode", 6}, {"episodeTitle", own}}
                             << QStringLiteral("T1 · E6 — Recap");
}

void QmlScreensLoadTests::nowWatchingDescribesMoviesAndSpecials() {
    QFETCH(QVariantMap, item);
    QFETCH(QString, expected);
    item.insert(QStringLiteral("key"), QStringLiteral("plex:1"));
    item.insert(QStringLiteral("selected"), true);
    QQmlPropertyMap controller;
    controller.insert(QStringLiteral("current"), item);
    controller.insert(QStringLiteral("sessions"), QVariantList{item});
    controller.insert(QStringLiteral("active"), true);
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("nowWatchingController"), &controller);
    const auto window = Show(engine, QStringLiteral("NowWatchingScreen.qml"));
    QVERIFY(window);

    // Once in the session card and once in the details.
    QCOMPARE(VisibleTexts(*window).count(expected), 2);
}

void QmlScreensLoadTests::historyDescribesMoviesAndSpecials() {
    const auto record = [](const QString &key, const EpisodeCandidateData &data, const RecognitionStatus status,
                           const QString &diagnostic = {}, const QString &plugin = QStringLiteral("plex")) {
        auto value = RecognitionRecord::create({.id = PlaybackSessionId::create(plugin, key).value()},
                                               EpisodeCandidate::create(data).value(), QDateTime::currentDateTimeUtc());
        value.transitionTo(status, QDateTime::currentDateTimeUtc());
        value.setDiagnostic(diagnostic);
        return value;
    };
    RecognitionListModel model;
    model.SetRecords({record("a", {.title = "Film", .mediaId = 1, .episode = 1}, RecognitionStatus::MarkedWatched),
                      record("b", {.title = "Show", .mediaId = 2, .specialLabel = "13.5"}, RecognitionStatus::SpecialWatched),
                      record("c", {.title = "Show", .mediaId = 2}, RecognitionStatus::SpecialWatched, {}, "manual"),
                      record("d", {.title = "Unknown film"}, RecognitionStatus::Incomplete, "duration-unknown"),
                      record("e", {.title = "Show", .mediaId = 2, .season = 1, .episode = 6}, RecognitionStatus::Incomplete)},
                     {{1, QStringLiteral("Film")}, {2, QStringLiteral("Show")}}, {1});
    model.SetPluginNames([](const QString &id) { return id == QStringLiteral("plex") ? QStringLiteral("Plex") : id; });
    HistoryController controller(model);
    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("recognitionController"), &controller);
    const auto window = Show(engine, QStringLiteral("EpisodeRecognitionScreen.qml"));
    QVERIFY(window);

    const auto texts = VisibleTexts(*window);
    for (const auto &title : {QStringLiteral("Film — Episódio único"), QStringLiteral("Show — Especial 13.5"),
                              QStringLiteral("Show — Especial"), QStringLiteral("Unknown film"),
                              QStringLiteral("Show — T1 E6")}) {
        QVERIFY2(texts.contains(title), qPrintable(title + QStringLiteral(" not in ") + texts.join('|')));
    }
    const auto all = texts.join(QLatin1Char('|'));
    QCOMPARE(all.count(QStringLiteral("Assistido, sem alterar o progresso · ")), 2);
    QCOMPARE(all.count(QStringLiteral("Duração desconhecida; progresso não alterado · ")), 1);
    QCOMPARE(all.count(QStringLiteral("Encerrado antes do tempo mínimo · ")), 1);
    QCOMPARE(all.count(QStringLiteral(" · Plex · ")), 4);
    QCOMPARE(all.count(QStringLiteral(" · Manual · ")), 1);
}

void QmlScreensLoadTests::percentFieldAcceptsZeroToOneHundred() {
    QQmlEngine engine;
    QQmlComponent component(&engine, ScreenUrl(QStringLiteral("PluginSettingField.qml")));
    const std::unique_ptr<QObject> field(component.createWithInitialProperties(
        {{QStringLiteral("field"), QVariantMap{{"key", "episodeCompletionPercent"}, {"type", "number"}, {"label", "Percent"},
                                               {"description", "Text"}, {"value", 0}, {"minimum", 0}, {"maximum", 100}}}}));

    QVERIFY2(field, qPrintable(component.errorString()));
    const auto children = field->findChildren<QQuickItem *>();
    const auto spin = std::find_if(children.cbegin(), children.cend(), [](const QQuickItem *item) {
        return item->property("stepperWidth").isValid();
    });
    QVERIFY(spin != children.cend());
    QCOMPARE((*spin)->property("from").toInt(), 0);
    QCOMPARE((*spin)->property("to").toInt(), 100);
    QCOMPARE((*spin)->property("value").toInt(), 0);
}

QTEST_MAIN(QmlScreensLoadTests)
#include "QmlScreensLoadTests.moc"
