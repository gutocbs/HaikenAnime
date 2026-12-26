#include <QFile>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStringListModel>
#include <QtTest>

#include <memory>

#include "../../src/presentation/settings/PluginSettingsController.h"
#include "PluginTestSupport.h"

namespace {
const auto Plain = QStringLiteral("plain");
const auto Stream = QStringLiteral("stream");

/// The real controller over fake plugins: one without optional parts and one with an account and remote options.
struct PluginFixture {
    PluginFixture() {
        auto plainPlugin = std::make_unique<FakePlugin>(Plain);
        auto streamPlugin = std::make_unique<FakePlugin>(Stream);
        plain = plainPlugin.get();
        stream = streamPlugin.get();
        plain->schema.displayName = QStringLiteral("Plain");
        plain->status = {PluginStatusKind::Ready, QStringLiteral("Ready")};
        plain->schema.fields.append(
            {{.key = QStringLiteral("path"), .type = PluginSettingType::Text, .label = QStringLiteral("Path"),
              .required = true, .defaultValue = QStringLiteral("player.exe")},
             {.key = QStringLiteral("seconds"), .type = PluginSettingType::Number, .label = QStringLiteral("Seconds"),
              .defaultValue = 180, .minimum = 30, .maximum = 3600},
             {.key = QStringLiteral("quality"), .type = PluginSettingType::Selection, .label = QStringLiteral("Quality"),
              .defaultValue = QStringLiteral("auto"), .options = {{QStringLiteral("auto"), QStringLiteral("Auto")}}},
             {.key = QStringLiteral("apiKey"), .type = PluginSettingType::Secret, .label = QStringLiteral("Key")}});
        stream->schema.displayName = QStringLiteral("Stream");
        stream->status = {PluginStatusKind::ActionNeeded, QStringLiteral("Sign in again")};
        stream->account = &account;
        stream->options = &options;
        stream->schema.fields.append(
            {{.key = QStringLiteral("server"), .type = PluginSettingType::RemoteSelection, .label = QStringLiteral("Server")},
             {.key = QStringLiteral("users"), .type = PluginSettingType::RemoteMultiSelection,
              .label = QStringLiteral("Users"), .dependsOn = QStringLiteral("server")}});
        repository.stored.insert(Stream, {{QStringLiteral("server"), QStringLiteral("a")},
                                          {QStringLiteral("users"), QStringLiteral("99")}});
        registry.registerPlugin(std::move(plainPlugin));
        registry.registerPlugin(std::move(streamPlugin));
    }

    /// Registers the settings and shows the screen in an offscreen window, so the rows exist.
    void Show() {
        QString error;
        settings.registerSchema({.pluginId = QStringLiteral("rules"), .displayName = QStringLiteral("Rules"),
                                 .fields = {{.key = QStringLiteral("minimum"), .type = PluginSettingType::Number,
                                             .label = QStringLiteral("Minimum"), .defaultValue = 120}}}, error);
        for (const auto *plugin : registry.plugins()) settings.registerSchema(plugin->SettingsSchema(), error);
        controller = std::make_unique<PluginSettingsController>(
            settings, registry, QStringLiteral("rules"), [this](const QString &id) {
                if (auto *plugin = registry.plugin(id)) {
                    plugin->SetEnabled(settings.SavedValues(id).value(PluginEnabledKey).toBool());
                }
            });
        engine.rootContext()->setContextProperty(QStringLiteral("pluginSettingsController"), controller.get());
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(
                                             HAIKENANIME_TEST_SOURCE_DIR "/resources/qml/PluginSettingsScreen.qml")));
        auto *item = qobject_cast<QQuickItem *>(component.create());
        QVERIFY2(item, qPrintable(component.errorString()));
        window.resize(900, 1000);
        item->setParent(window.contentItem());
        item->setParentItem(window.contentItem());
        item->setWidth(900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
    }

    [[nodiscard]] QList<QQuickItem *> Visible(const QString &name) const {
        QList<QQuickItem *> result;
        QList<QQuickItem *> pending{window.contentItem()};
        while (!pending.isEmpty()) {
            auto *item = pending.takeFirst();
            if (!item->isVisible()) continue;
            if (item->objectName() == name) result.append(item);
            pending.append(item->childItems());
        }
        return result;
    }
    [[nodiscard]] QStringList Texts(const QString &name) const {
        QStringList result;
        for (const auto *item : Visible(name)) result.append(item->property("text").toString());
        return result;
    }
    void Click(QQuickItem *item) {
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                          item->mapToScene({item->width() / 2, item->height() / 2}).toPoint());
    }

    MemoryPluginSettings repository;
    MemoryPluginSecrets secrets;
    FakeAccount account;
    FakeOptionsSource options;
    PluginSettingsService settings{repository, secrets};
    PluginRegistry registry;
    FakePlugin *plain = nullptr;
    FakePlugin *stream = nullptr;
    std::unique_ptr<PluginSettingsController> controller;
    QQmlEngine engine;
    QQuickWindow window;
};

class FakeAccountController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString accountState MEMBER accountState NOTIFY changed)
    Q_PROPERTY(QString accountName MEMBER accountName NOTIFY changed)
    Q_PROPERTY(QString accountMessage MEMBER accountMessage NOTIFY changed)

public:
    QString accountState = QStringLiteral("disconnected");
    QString accountName = QStringLiteral("<b>Ana</b>");
    QString accountMessage = QStringLiteral("Reason");

    Q_INVOKABLE void Connect() { calls.append(QStringLiteral("connect")); }
    Q_INVOKABLE void CancelConnect() { calls.append(QStringLiteral("cancel")); }
    Q_INVOKABLE void Disconnect() { calls.append(QStringLiteral("disconnect")); }

    QStringList calls;

signals:
    void changed();
};

class FakeRecognitionController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *records READ records CONSTANT)
    Q_PROPERTY(bool hasMore READ hasMore CONSTANT)
    Q_PROPERTY(QString errorMessage READ errorMessage CONSTANT)

public:
    QObject *records() { return &model_; }
    bool hasMore() const { return false; }
    QString errorMessage() const { return {}; }

    Q_INVOKABLE void Reload() {}
    Q_INVOKABLE void LoadMore() {}
    Q_INVOKABLE bool Remove(qint64) { return true; }

private:
    QStringListModel model_;
};

class FakeNowWatchingController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active CONSTANT)
    Q_PROPERTY(QVariantList sessions READ sessions CONSTANT)
    Q_PROPERTY(QString selectedSessionKey READ selectedSessionKey CONSTANT)
    Q_PROPERTY(QVariantMap current READ current CONSTANT)

public:
    bool active() const { return true; }
    QVariantList sessions() const {
        auto first = current();
        first.insert("key", "plex:a");
        first.insert("selected", true);
        return {first, QVariantMap{{"key", "mpv:b"}, {"associated", false}, {"sourceTitle", "ep02.mkv"},
                                   {"episode", 2}, {"source", "mpv"}, {"user", "local"}, {"selected", false}}};
    }
    QString selectedSessionKey() const { return QStringLiteral("plex:a"); }
    QVariantMap current() const {
        return {{"associated", true}, {"animeTitle", "One Piece"}, {"progress", "5/12"}, {"listStatus", "current"},
                {"season", 1}, {"episode", 6}, {"episodeTitle", "Romance Dawn"}, {"summary", "Luffy sets sail."},
                {"duration", "24 min"}, {"airDate", "20/10/1999"}, {"source", "Plex"}, {"user", "owner"},
                {"device", "TV"}, {"sourceTitle", "One Piece"}};
    }
    Q_INVOKABLE void SelectSession(const QString &) {}
};

QString source(const QString &name) {
    QFile file(QStringLiteral(HAIKENANIME_TEST_SOURCE_DIR "/resources/qml/") + name);
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll()) : QString();
}

QUrl url(const QString &name) {
    return QUrl::fromLocalFile(QStringLiteral(HAIKENANIME_TEST_SOURCE_DIR "/resources/qml/") + name);
}

const QStringList RecognitionFiles{QStringLiteral("PluginSettingsScreen.qml"), QStringLiteral("PluginSettingField.qml"),
                                   QStringLiteral("EpisodeRecognitionScreen.qml"), QStringLiteral("NowWatchingScreen.qml"),
                                   QStringLiteral("PluginAccountSection.qml"), QStringLiteral("PluginFormActions.qml"),
                                   QStringLiteral("PluginListRow.qml"), QStringLiteral("PluginPage.qml"),
                                   QStringLiteral("PluginRemoteOptions.qml"), QStringLiteral("PluginStatusBadge.qml")};
}

class QmlRecognitionStructureTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void pluginListShowsEveryPluginAndTheRules();
    void rowOpensThePage_data();
    void rowOpensThePage();
    void keyboardFocusFollowsThePage();
    void switchOnTheListActsAtOnce();
    void failedSwitchReturnsToTheRealState_data();
    void failedSwitchReturnsToTheRealState();
    void pageWithoutOptionalPartsShowsOnlyItsOptions();
    void editedFieldReturnsAfterDiscard();
    void pageShowsRemoteOptionsInEveryState();
    void unreadableSettingsAreBlocked();
    void accountSectionLoadsInEveryState_data();
    void accountSectionLoadsInEveryState();
    void recognitionScreenLoadsWithController();
    void qmlHasNoTimersNetworkOrPlayerParsing();
    void qmlNeverDisplaysSecretsOrUsesNativeButtons();
    void secretInputIsPasswordAndStartsEmpty();
    void nowWatchingScreenLoadsWithController();
    void recognitionTextsDoNotNamePlugins();
};

void QmlRecognitionStructureTests::init() {
    QTest::failOnWarning(QRegularExpression(QStringLiteral(R"(/Plugin\w+\.qml:\d+)")));
}

void QmlRecognitionStructureTests::pluginListShowsEveryPluginAndTheRules() {
    PluginFixture fixture;
    fixture.stream->enabled = false;
    fixture.Show();

    QCOMPARE(fixture.Visible(QStringLiteral("pluginRow")).size(), 2);
    QCOMPARE(fixture.Texts(QStringLiteral("statusText")).size(), 2);
    QVERIFY(fixture.Texts(QStringLiteral("statusText")).contains(QStringLiteral("Ready")));
    QVERIFY(!fixture.Texts(QStringLiteral("statusText")).contains(QStringLiteral("Sign in again")));
    QCOMPARE(fixture.Visible(QStringLiteral("saveButton")).size(), 1);
    QVERIFY(fixture.Visible(QStringLiteral("unsavedText")).isEmpty());
    for (auto *control : fixture.Visible(QStringLiteral("enabledSwitch"))) {
        const auto name = QQmlProperty::read(control, QStringLiteral("Accessible.name"), qmlContext(control)).toString();
        QVERIFY2(name.contains(QStringLiteral("Plain")) || name.contains(QStringLiteral("Stream")), qPrintable(name));
    }
}

void QmlRecognitionStructureTests::rowOpensThePage_data() {
    QTest::addColumn<int>("key");
    QTest::newRow("click") << 0;
    QTest::newRow("enter") << static_cast<int>(Qt::Key_Return);
    QTest::newRow("space") << static_cast<int>(Qt::Key_Space);
}

void QmlRecognitionStructureTests::rowOpensThePage() {
    QFETCH(int, key);
    PluginFixture fixture;
    fixture.Show();
    auto *row = fixture.Visible(QStringLiteral("pluginRow")).first();
    const auto name = row->property("plugin").toMap().value(QStringLiteral("displayName")).toString();

    if (key == 0) {
        QTest::mouseClick(&fixture.window, Qt::LeftButton, Qt::NoModifier, row->mapToScene({30, 20}).toPoint());
    } else {
        row->forceActiveFocus();
        QTest::keyClick(&fixture.window, static_cast<Qt::Key>(key));
    }

    QTRY_COMPARE(fixture.Texts(QStringLiteral("pluginName")), QStringList{name});
    QVERIFY(fixture.Visible(QStringLiteral("pluginRow")).isEmpty());
    fixture.Click(fixture.Visible(QStringLiteral("backButton")).first());
    QTRY_COMPARE(fixture.Visible(QStringLiteral("pluginRow")).size(), 2);
}

void QmlRecognitionStructureTests::keyboardFocusFollowsThePage() {
    PluginFixture fixture;
    fixture.Show();
    QVERIFY(!fixture.window.activeFocusItem() || fixture.window.activeFocusItem()->objectName() != QStringLiteral("pluginRow"));
    auto *row = fixture.Visible(QStringLiteral("pluginRow")).last();
    const auto id = row->property("plugin").toMap().value(QStringLiteral("id"));
    row->forceActiveFocus(Qt::TabFocusReason);

    QTest::keyClick(&fixture.window, Qt::Key_Return);

    QTRY_COMPARE(fixture.Visible(QStringLiteral("backButton")).size(), 1);
    QCOMPARE(fixture.window.activeFocusItem(), fixture.Visible(QStringLiteral("backButton")).first());
    QTest::keyClick(&fixture.window, Qt::Key_Space);
    QTRY_COMPARE(fixture.Visible(QStringLiteral("pluginRow")).size(), 2);
    auto *focused = fixture.window.activeFocusItem();
    QVERIFY(focused);
    QCOMPARE(focused->objectName(), QStringLiteral("pluginRow"));
    QCOMPARE(focused->property("plugin").toMap().value(QStringLiteral("id")), id);
}

void QmlRecognitionStructureTests::switchOnTheListActsAtOnce() {
    PluginFixture fixture;
    fixture.Show();
    auto *control = fixture.Visible(QStringLiteral("enabledSwitch")).first();
    const bool isPlain = fixture.Visible(QStringLiteral("pluginRow")).first()->property("plugin").toMap()
                             .value(QStringLiteral("id")).toString() == Plain;
    auto *plugin = isPlain ? fixture.plain : fixture.stream;

    fixture.Click(control);

    QVERIFY(!plugin->enabled);
    QVERIFY(!control->property("checked").toBool());
    // The row was not opened nor recreated, so the keyboard focus stays on the switch.
    QCOMPARE(fixture.Visible(QStringLiteral("enabledSwitch")).first(), control);
    fixture.Click(control);
    QVERIFY(plugin->enabled);
    QVERIFY(control->property("checked").toBool());
}

void QmlRecognitionStructureTests::failedSwitchReturnsToTheRealState_data() {
    QTest::addColumn<bool>("onPage");
    QTest::newRow("list") << false;
    QTest::newRow("page") << true;
}

void QmlRecognitionStructureTests::failedSwitchReturnsToTheRealState() {
    QFETCH(bool, onPage);
    PluginFixture fixture;
    fixture.repository.failWrites = true;
    fixture.Show();
    if (onPage) fixture.controller->OpenPlugin(Plain);
    QTRY_COMPARE(fixture.Visible(QStringLiteral("pluginName")).size(), onPage ? 1 : 0);
    auto *control = fixture.Visible(QStringLiteral("enabledSwitch")).first();

    for (int attempt = 0; attempt < 2; ++attempt) {
        fixture.Click(control);
        QVERIFY(control->property("checked").toBool());
        QCOMPARE(fixture.Visible(QStringLiteral("switchError")).size(), 1);
    }
}

void QmlRecognitionStructureTests::pageWithoutOptionalPartsShowsOnlyItsOptions() {
    PluginFixture fixture;
    fixture.Show();
    fixture.controller->OpenPlugin(Plain);

    QTRY_COMPARE(fixture.Texts(QStringLiteral("pluginName")), QStringList{QStringLiteral("Plain")});
    QVERIFY(fixture.Visible(QStringLiteral("accountTitle")).isEmpty());
    QVERIFY(fixture.Visible(QStringLiteral("option")).isEmpty());
    QCOMPARE(fixture.Visible(QStringLiteral("testButton")).size(), 1);
    QVERIFY(!fixture.Visible(QStringLiteral("saveButton")).first()->isEnabled());
}

void QmlRecognitionStructureTests::editedFieldReturnsAfterDiscard() {
    PluginFixture fixture;
    fixture.Show();
    fixture.controller->OpenPlugin(Plain);
    QTRY_COMPARE(fixture.Visible(QStringLiteral("textInput")).size(), 1);
    auto *input = fixture.Visible(QStringLiteral("textInput")).first();
    input->forceActiveFocus();
    QTest::keyClick(&fixture.window, Qt::Key_X);
    QTest::keyClick(&fixture.window, Qt::Key_Return);
    QTRY_VERIFY(fixture.Visible(QStringLiteral("discardButton")).first()->isEnabled());
    QCOMPARE(fixture.Visible(QStringLiteral("textInput")).first(), input);

    fixture.Click(fixture.Visible(QStringLiteral("discardButton")).first());

    QCOMPARE(input->property("text").toString(), QStringLiteral("player.exe"));
}

void QmlRecognitionStructureTests::pageShowsRemoteOptionsInEveryState() {
    PluginFixture fixture;
    fixture.Show();
    fixture.controller->OpenPlugin(Stream);
    QTRY_COMPARE(fixture.Visible(QStringLiteral("accountTitle")).size(), 1);
    QCOMPARE(fixture.Texts(QStringLiteral("optionsMessage")).size(), 2);
    QVERIFY(fixture.Texts(QStringLiteral("optionsMessage")).first().startsWith(QStringLiteral("Carregando")));

    fixture.options.requests.takeFirst().completion({.succeeded = false, .options = {}, .safeMessage = QStringLiteral("Down")});
    QTRY_VERIFY(fixture.Texts(QStringLiteral("optionsMessage")).contains(QStringLiteral("Down")));
    fixture.Click(fixture.Visible(QStringLiteral("retryButton")).first());
    QCOMPARE(fixture.options.requests.last().key, QStringLiteral("server"));

    fixture.options.requests.takeLast().completion(
        {.succeeded = true, .options = {{QStringLiteral("a"), QStringLiteral("Server A")}, {QStringLiteral("b"), QStringLiteral("Server B")}},
         .safeMessage = {}});
    fixture.options.requests.takeLast().completion(
        {.succeeded = true, .options = {{QStringLiteral("1"), QStringLiteral("Ana")}}, .safeMessage = {}});
    QTRY_COMPARE(fixture.Visible(QStringLiteral("option")).size(), 4);
    QStringList checked;
    QQuickItem *other = nullptr;
    for (auto *option : fixture.Visible(QStringLiteral("option"))) {
        if (option->property("checked").toBool()) checked.append(option->property("text").toString());
        if (option->property("text").toString() == QStringLiteral("Server B")) other = option;
    }
    checked.sort();
    QCOMPARE(checked, (QStringList{QString::fromUtf8("Indisponível no momento (99)"), QStringLiteral("Server A")}));

    QVERIFY(other);
    fixture.Click(other);
    QVERIFY(other->property("checked").toBool());
    QCOMPARE(fixture.settings.values(Stream).value(QStringLiteral("server")).toString(), QStringLiteral("b"));

    fixture.account.currentState = PluginAccountState::NeedsLogin;
    fixture.stream->ReportStatus(fixture.stream->status);
    QTRY_VERIFY(fixture.Visible(QStringLiteral("option")).isEmpty());
    QCOMPARE(fixture.Visible(QStringLiteral("optionsMessage")).size(), 2);
}

void QmlRecognitionStructureTests::unreadableSettingsAreBlocked() {
    PluginFixture fixture;
    fixture.repository.unreadable = {Plain, QStringLiteral("rules")};
    fixture.plain->enabled = false;
    fixture.Show();
    int blocked = 0;
    for (const auto *control : fixture.Visible(QStringLiteral("enabledSwitch"))) blocked += control->isEnabled() ? 0 : 1;
    QCOMPARE(blocked, 1);

    fixture.controller->OpenPlugin(Plain);

    QTRY_COMPARE(fixture.Visible(QStringLiteral("unreadableText")).size(), 1);
    QVERIFY(!fixture.Visible(QStringLiteral("enabledSwitch")).first()->isEnabled());
    QVERIFY(!fixture.Visible(QStringLiteral("saveButton")).first()->isEnabled());
    QVERIFY(!fixture.Visible(QStringLiteral("testButton")).first()->isEnabled());
    QVERIFY(fixture.Visible(QStringLiteral("textInput")).isEmpty());
}

void QmlRecognitionStructureTests::accountSectionLoadsInEveryState_data() {
    QTest::addColumn<QString>("title");
    QTest::addColumn<QStringList>("actions");
    const auto text = [](const char *value) { return QString::fromUtf8(value); };
    QTest::newRow("disconnected") << text("Conta não conectada") << QStringList{"connect"};
    QTest::newRow("connecting") << text("Aguardando login…") << QStringList{"cancel"};
    QTest::newRow("connected") << text("Conectado como <b>Ana</b>") << QStringList{"disconnect"};
    QTest::newRow("needsLogin") << text("Entre novamente") << QStringList({"connect", "disconnect"});
    QTest::newRow("unavailable") << text("Conta indisponível no momento") << QStringList({"connect", "disconnect"});
}

void QmlRecognitionStructureTests::accountSectionLoadsInEveryState() {
    QFETCH(QString, title);
    QFETCH(QStringList, actions);
    QTest::failOnWarning(QRegularExpression(QStringLiteral(".+")));
    QQmlEngine engine;
    FakeAccountController controller;
    controller.accountState = QString::fromLatin1(QTest::currentDataTag());
    QQmlComponent component(&engine, url(QStringLiteral("PluginAccountSection.qml")));

    std::unique_ptr<QObject> object(
        component.createWithInitialProperties({{QStringLiteral("controller"), QVariant::fromValue(&controller)}}));

    QVERIFY2(object, qPrintable(component.errorString()));
    QCOMPARE(object->findChild<QObject *>(QStringLiteral("accountTitle"))->property("text").toString(), title);
    for (const auto &name : {"connectButton", "cancelButton", "disconnectButton"}) {
        auto *button = object->findChild<QObject *>(QLatin1StringView(name));
        if (button->property("visible").toBool()) QMetaObject::invokeMethod(button, "clicked");
    }
    QCOMPARE(controller.calls, actions);
}

void QmlRecognitionStructureTests::recognitionScreenLoadsWithController() {
    QQmlEngine engine;
    FakeRecognitionController controller;
    engine.rootContext()->setContextProperty(QStringLiteral("recognitionController"), &controller);
    QQmlComponent component(&engine, url(QStringLiteral("EpisodeRecognitionScreen.qml")));

    std::unique_ptr<QObject> object(component.create());

    QVERIFY2(object, qPrintable(component.errorString()));
}

void QmlRecognitionStructureTests::qmlHasNoTimersNetworkOrPlayerParsing() {
    const QStringList forbidden{QStringLiteral("Timer"), QStringLiteral("XMLHttpRequest"), QStringLiteral("graphql"), QStringLiteral("anilist.co"),
                                QStringLiteral("time-pos"), QStringLiteral("status/sessions"), QStringLiteral("plex.tv"),
                                QStringLiteral("input-ipc-server"), QStringLiteral("viewOffset")};
    for (const auto &file : RecognitionFiles) {
        const auto text = source(file);
        QVERIFY2(!text.isEmpty(), qPrintable(file));
        for (const auto &word : forbidden) {
            QVERIFY2(!text.contains(word, Qt::CaseInsensitive), qPrintable(file + QStringLiteral(": ") + word));
        }
    }
}

void QmlRecognitionStructureTests::qmlNeverDisplaysSecretsOrUsesNativeButtons() {
    const QRegularExpression nativeButton(QStringLiteral(R"((?:^|[^\w.])(?:Basic\.)?Button\s*\{)"),
                                          QRegularExpression::MultilineOption);
    for (const auto &file : RecognitionFiles) {
        const auto text = source(file);
        QVERIFY2(!text.contains(QStringLiteral("authToken")), qPrintable(file));
        QVERIFY2(!text.contains(QStringLiteral("accessToken")), qPrintable(file));
        QVERIFY2(!nativeButton.match(text).hasMatch(), qPrintable(file));
    }
}

void QmlRecognitionStructureTests::secretInputIsPasswordAndStartsEmpty() {
    const auto text = source(QStringLiteral("PluginSettingField.qml"));
    const auto start = text.indexOf(QStringLiteral("id: secretInput"));
    QVERIFY(start >= 0);
    const auto block = text.mid(start, text.indexOf(QLatin1Char('}'), start) - start);

    QVERIFY(block.contains(QStringLiteral("echoMode: TextInput.Password")));
    QVERIFY(block.contains(QStringLiteral("text: \"\"")));
    QVERIFY(!block.contains(QStringLiteral("text: field.value")));
}

void QmlRecognitionStructureTests::nowWatchingScreenLoadsWithController() {
    QQmlEngine engine;
    FakeNowWatchingController controller;
    engine.rootContext()->setContextProperty(QStringLiteral("nowWatchingController"), &controller);
    QQmlComponent component(&engine, url(QStringLiteral("NowWatchingScreen.qml")));

    std::unique_ptr<QObject> object(component.create());

    QVERIFY2(object, qPrintable(component.errorString()));
}

void QmlRecognitionStructureTests::recognitionTextsDoNotNamePlugins() {
    for (const auto &file : RecognitionFiles) {
        const auto text = source(file);
        QVERIFY2(!text.contains(QStringLiteral("pelo mpv"), Qt::CaseInsensitive), qPrintable(file));
        QVERIFY2(!text.contains(QStringLiteral("pelo Plex"), Qt::CaseInsensitive), qPrintable(file));
        if (!file.startsWith(QStringLiteral("Plugin"))) continue;
        for (const auto *name : {"mpv", "plex", "crunchyroll"}) {
            QVERIFY2(!text.contains(QLatin1StringView(name), Qt::CaseInsensitive), qPrintable(file));
        }
    }
}

QTEST_MAIN(QmlRecognitionStructureTests)
#include "QmlRecognitionStructureTests.moc"
