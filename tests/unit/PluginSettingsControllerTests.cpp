#include <QSignalSpy>
#include <QtTest>

#include "../../src/presentation/settings/PluginSettingsController.h"
#include "PluginTestSupport.h"

namespace {
const auto Rules = QStringLiteral("rules");
const auto Player = QStringLiteral("player");
const auto Stream = QStringLiteral("stream");
const auto Server = QStringLiteral("server");
const auto Users = QStringLiteral("users");

PluginOptionsResult Options(const QList<PluginSettingOption> &options) {
    return {.succeeded = true, .options = options, .safeMessage = {}};
}

const PluginOptionsResult Servers = Options({{QStringLiteral("a"), QStringLiteral("Server A")},
                                             {QStringLiteral("b"), QStringLiteral("Server B")}});
const PluginOptionsResult People = Options({{QStringLiteral("1"), QStringLiteral("Ana")},
                                            {QStringLiteral("7"), QStringLiteral("Bia")}});
}

/// Runs only with fake plugins: a plugin with an account and remote options must need nothing from the controller.
class PluginSettingsControllerTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void listsThePluginsWithoutTheRules();
    void stateFollowsThePlugin_data();
    void stateFollowsThePlugin();
    void unreadablePluginIsOffAndExplained();
    void draftIsMarkedAsUnsavedAfterLeavingThePage();
    void statusChangeNotifiesTheScreen();
    void switchIsSavedAndAppliedAtOnce();
    void failedSwitchKeepsTheRealStateAndExplains();
    void failedSwitchShowsAPlainMessageAndLogsTheReason();
    void switchErrorIsClearedAfter_data();
    void switchErrorIsClearedAfter();
    void savingAPageAppliesOnlyThatPlugin();
    void savingTheRulesAppliesOnlyTheRules();
    void openPluginDescribesThePage();
    void unknownPluginDoesNotOpenAPage();
    void accountStateHasAName_data();
    void accountStateHasAName();
    void accountActionsReachTheAccount();
    void failedDisconnectIsExplained();
    void pluginWithoutAnAccountIgnoresAccountActions();
    void openingAPageLoadsItsOptions_data();
    void openingAPageLoadsItsOptions();
    void optionsWaitForTheParentField();
    void connectingTheAccountLoadsTheOptions();
    void losingTheAccountDropsTheOptions();
    void changingTheParentReloadsTheDependentOptions();
    void choosingTheSameParentLoadsNothing();
    void lateAnswersAreIgnored_data();
    void lateAnswersAreIgnored();
    void failedOptionsKeepTheSavedValueAndCanBeRetried();
    void selectingUsersAddsAndRemovesIds();
    void savedOptionMissingFromTheListStaysSelected();
    void discardRestoresTheServerAndItsUsers();
    void connectionTestShowsItsResult();
    void testResultOfAClosedPageIsDropped();
    void controllerCanBeDestroyedBeforeTheRegistry();

private:
    std::unique_ptr<PluginSettingsController> Controller();
    /// Opens the page of the plugin with an account and remote options.
    std::unique_ptr<PluginSettingsController> StreamPage();
    void Store(const QString &server, const QString &users);
    static QVariantMap Entry(const PluginSettingsController &controller, const QString &id);
    static QVariantMap Remote(const PluginSettingsController &controller, const QString &key);
    /// "id" when selected and available, "id!" when selected but missing from the list.
    static QStringList Selected(const PluginSettingsController &controller, const QString &key);
    static PluginSettingsForm &Page(const PluginSettingsController &controller);
    /// Answers the oldest request of the field.
    void Answer(const QString &key, const PluginOptionsResult &result);
    [[nodiscard]] QStringList RequestedKeys() const;

    MemoryPluginSettings repository;
    MemoryPluginSecrets secrets;
    FakeAccount account;
    FakeOptionsSource options;
    std::unique_ptr<PluginSettingsService> settings;
    std::unique_ptr<PluginRegistry> registry;
    FakePlugin *player = nullptr;
    FakePlugin *stream = nullptr;
    QStringList applied;
    QStringList warnings;
};

void PluginSettingsControllerTests::init() {
    repository = MemoryPluginSettings();
    secrets = MemoryPluginSecrets();
    account = FakeAccount();
    options.requests.clear();
    applied.clear();
    warnings.clear();
    registry = std::make_unique<PluginRegistry>();
    auto playerPlugin = std::make_unique<FakePlugin>(Player);
    auto streamPlugin = std::make_unique<FakePlugin>(Stream);
    player = playerPlugin.get();
    stream = streamPlugin.get();
    player->schema.displayName = QStringLiteral("Player");
    player->schema.fields.first().label = QStringLiteral("Open in the player");
    player->schema.fields.first().description = QStringLiteral("Help of the switch");
    player->schema.fields.append({.key = QStringLiteral("path"), .type = PluginSettingType::Text,
                                  .label = QStringLiteral("Path"), .required = true,
                                  .defaultValue = QStringLiteral("player.exe")});
    stream->account = &account;
    stream->options = &options;
    stream->schema.fields.append({.key = Server, .type = PluginSettingType::RemoteSelection,
                                  .label = QStringLiteral("Server")});
    stream->schema.fields.append({.key = Users, .type = PluginSettingType::RemoteMultiSelection,
                                  .label = QStringLiteral("Users"), .dependsOn = Server});
    QVERIFY(registry->registerPlugin(std::move(playerPlugin)));
    QVERIFY(registry->registerPlugin(std::move(streamPlugin)));
}

std::unique_ptr<PluginSettingsController> PluginSettingsControllerTests::Controller() {
    settings = std::make_unique<PluginSettingsService>(repository, secrets);
    QString error;
    settings->registerSchema({.pluginId = Rules, .displayName = Rules,
                              .fields = {{.key = QStringLiteral("seconds"), .type = PluginSettingType::Number,
                                          .label = QStringLiteral("Seconds"), .defaultValue = 180}}}, error);
    for (const auto *plugin : registry->plugins()) settings->registerSchema(plugin->SettingsSchema(), error);
    return std::make_unique<PluginSettingsController>(*settings, *registry, Rules, [this](const QString &id) {
        applied.append(id);
        if (auto *plugin = registry->plugin(id)) {
            plugin->SetEnabled(settings->SavedValues(id).value(PluginEnabledKey).toBool());
        }
    }, [this](const QString &message) { warnings.append(message); });
}

std::unique_ptr<PluginSettingsController> PluginSettingsControllerTests::StreamPage() {
    auto controller = Controller();
    controller->OpenPlugin(Stream);
    return controller;
}

void PluginSettingsControllerTests::Store(const QString &server, const QString &users) {
    repository.stored.insert(Stream, {{Server, server}, {Users, users}});
}

QVariantMap PluginSettingsControllerTests::Entry(const PluginSettingsController &controller, const QString &id) {
    for (const auto &entry : controller.plugins()) {
        if (entry.toMap().value(QStringLiteral("id")) == id) return entry.toMap();
    }
    return {};
}

QVariantMap PluginSettingsControllerTests::Remote(const PluginSettingsController &controller, const QString &key) {
    return controller.remoteOptions().value(key).toMap();
}

QStringList PluginSettingsControllerTests::Selected(const PluginSettingsController &controller, const QString &key) {
    QStringList result;
    for (const auto &entry : Remote(controller, key).value(QStringLiteral("items")).toList()) {
        const auto item = entry.toMap();
        if (!item.value(QStringLiteral("selected")).toBool()) continue;
        result.append(item.value(QStringLiteral("id")).toString()
                      + (item.value(QStringLiteral("available")).toBool() ? QString() : QStringLiteral("!")));
    }
    return result;
}

PluginSettingsForm &PluginSettingsControllerTests::Page(const PluginSettingsController &controller) {
    return *qobject_cast<PluginSettingsForm *>(controller.page());
}

void PluginSettingsControllerTests::Answer(const QString &key, const PluginOptionsResult &result) {
    for (qsizetype index = 0; index < options.requests.size(); ++index) {
        if (options.requests.at(index).key != key) continue;
        options.requests.takeAt(index).completion(result);
        return;
    }
    QFAIL("no pending request");
}

QStringList PluginSettingsControllerTests::RequestedKeys() const {
    QStringList keys;
    for (const auto &request : options.requests) keys.append(request.key);
    return keys;
}

void PluginSettingsControllerTests::listsThePluginsWithoutTheRules() {
    const auto controller = Controller();

    const auto plugins = controller->plugins();

    QCOMPARE(plugins.size(), 2);
    QCOMPARE(plugins.at(0).toMap().value(QStringLiteral("id")).toString(), Player);
    QCOMPARE(plugins.at(0).toMap().value(QStringLiteral("displayName")).toString(), QStringLiteral("Player"));
    QCOMPARE(plugins.at(1).toMap().value(QStringLiteral("id")).toString(), Stream);
    QVERIFY(controller->openPlugin().isEmpty());
    QCOMPARE(qobject_cast<PluginSettingsForm *>(controller->rules())->fields().size(), 1);
}

void PluginSettingsControllerTests::stateFollowsThePlugin_data() {
    QTest::addColumn<bool>("enabled");
    QTest::addColumn<PluginStatusKind>("kind");
    QTest::addColumn<QString>("state");
    QTest::newRow("off") << false << PluginStatusKind::Unavailable << "off";
    QTest::newRow("ready") << true << PluginStatusKind::Ready << "ready";
    QTest::newRow("connecting") << true << PluginStatusKind::Connecting << "connecting";
    QTest::newRow("action") << true << PluginStatusKind::ActionNeeded << "actionNeeded";
    QTest::newRow("unavailable") << true << PluginStatusKind::Unavailable << "unavailable";
}

void PluginSettingsControllerTests::stateFollowsThePlugin() {
    QFETCH(bool, enabled);
    QFETCH(PluginStatusKind, kind);
    QFETCH(QString, state);
    const auto controller = Controller();
    player->enabled = enabled;
    player->status = {kind, QStringLiteral("Reason")};

    const auto entry = Entry(*controller, Player);

    QCOMPARE(entry.value(QStringLiteral("enabled")).toBool(), enabled);
    QCOMPARE(entry.value(QStringLiteral("state")).toString(), state);
    // The last failure of a plugin that is off is not a problem to show.
    QCOMPARE(entry.value(QStringLiteral("statusText")).toString() == QStringLiteral("Reason"), enabled);
    QVERIFY(!entry.value(QStringLiteral("statusText")).toString().isEmpty());
}

void PluginSettingsControllerTests::unreadablePluginIsOffAndExplained() {
    repository.unreadable = {Stream};
    stream->enabled = false;
    const auto controller = StreamPage();

    const auto entry = Entry(*controller, Stream);

    QVERIFY(!entry.value(QStringLiteral("readable")).toBool());
    QCOMPARE(entry.value(QStringLiteral("state")).toString(), QStringLiteral("off"));
    QVERIFY(entry.value(QStringLiteral("statusText")).toString()
            != [&] { player->enabled = false; return Entry(*controller, Player); }().value(QStringLiteral("statusText")).toString());
    QVERIFY(!controller->SetEnabled(Stream, true));
    QVERIFY(applied.isEmpty());
    QVERIFY(options.requests.isEmpty());
    QVERIFY(controller->remoteOptions().isEmpty());
    QVERIFY(Entry(*controller, Player).value(QStringLiteral("readable")).toBool());
}

void PluginSettingsControllerTests::draftIsMarkedAsUnsavedAfterLeavingThePage() {
    const auto controller = Controller();
    controller->OpenPlugin(Player);
    QVERIFY(Page(*controller).SetValue(QStringLiteral("path"), QStringLiteral("other.exe")));

    controller->ClosePlugin();

    QVERIFY(controller->openPlugin().isEmpty());
    QVERIFY(Entry(*controller, Player).value(QStringLiteral("unsaved")).toBool());
    QVERIFY(!Entry(*controller, Stream).value(QStringLiteral("unsaved")).toBool());
}

void PluginSettingsControllerTests::statusChangeNotifiesTheScreen() {
    const auto controller = Controller();
    QSignalSpy changed(controller.get(), &PluginSettingsController::changed);

    player->ReportStatus({PluginStatusKind::Unavailable, QStringLiteral("Down")});

    QCOMPARE(changed.count(), 1);
}

void PluginSettingsControllerTests::switchIsSavedAndAppliedAtOnce() {
    const auto controller = Controller();
    controller->OpenPlugin(Player);
    QVERIFY(Page(*controller).SetValue(QStringLiteral("path"), QStringLiteral("other.exe")));

    QVERIFY(controller->SetEnabled(Player, false));

    QCOMPARE(applied, QStringList{Player});
    QCOMPARE(repository.stored.value(Player).value(PluginEnabledKey), QVariant(false));
    QVERIFY(repository.stored.value(Player).value(QStringLiteral("path")) != QStringLiteral("other.exe"));
    QVERIFY(Page(*controller).dirty());
    QVERIFY(!controller->openPlugin().value(QStringLiteral("enabled")).toBool());
}

void PluginSettingsControllerTests::failedSwitchKeepsTheRealStateAndExplains() {
    const auto controller = Controller();
    repository.failWrites = true;
    QSignalSpy changed(controller.get(), &PluginSettingsController::changed);

    QVERIFY(!controller->SetEnabled(Player, false));

    QVERIFY(Entry(*controller, Player).value(QStringLiteral("enabled")).toBool());
    QVERIFY(!Entry(*controller, Player).value(QStringLiteral("error")).toString().isEmpty());
    QVERIFY(Entry(*controller, Stream).value(QStringLiteral("error")).toString().isEmpty());
    QVERIFY(applied.isEmpty());
    QVERIFY(changed.count() > 0);

    repository.failWrites = false;
    QVERIFY(controller->SetEnabled(Player, false));
    QVERIFY(Entry(*controller, Player).value(QStringLiteral("error")).toString().isEmpty());
}

void PluginSettingsControllerTests::failedSwitchShowsAPlainMessageAndLogsTheReason() {
    const auto controller = Controller();
    repository.failWrites = true;

    QVERIFY(!controller->SetEnabled(Player, false));

    QCOMPARE(Entry(*controller, Player).value(QStringLiteral("error")).toString(),
             QStringLiteral("The change could not be saved. Try again."));
    QCOMPARE(warnings.size(), 1);
    QVERIFY(warnings.first().contains(Player));
    QVERIFY2(warnings.first().contains(QStringLiteral("disk full")), qPrintable(warnings.first()));
}

void PluginSettingsControllerTests::switchErrorIsClearedAfter_data() {
    QTest::addColumn<QString>("action");
    QTest::newRow("saving the page") << QStringLiteral("save");
    QTest::newRow("leaving the page") << QStringLiteral("leave");
}

void PluginSettingsControllerTests::switchErrorIsClearedAfter() {
    QFETCH(QString, action);
    const auto controller = Controller();
    controller->OpenPlugin(Player);
    repository.failWrites = true;
    QVERIFY(!controller->SetEnabled(Player, false));
    repository.failWrites = false;

    if (action == QStringLiteral("save")) {
        QVERIFY(Page(*controller).SetValue(QStringLiteral("path"), QStringLiteral("other.exe")));
        QVERIFY(Page(*controller).Save());
    } else {
        controller->ClosePlugin();
    }

    QVERIFY(Entry(*controller, Player).value(QStringLiteral("error")).toString().isEmpty());
}

void PluginSettingsControllerTests::savingAPageAppliesOnlyThatPlugin() {
    const auto controller = Controller();
    controller->OpenPlugin(Player);
    QVERIFY(Page(*controller).SetValue(QStringLiteral("path"), QStringLiteral("other.exe")));

    QVERIFY(Page(*controller).Save());

    QCOMPARE(applied, QStringList{Player});
    QVERIFY(!Entry(*controller, Player).value(QStringLiteral("unsaved")).toBool());
}

void PluginSettingsControllerTests::savingTheRulesAppliesOnlyTheRules() {
    const auto controller = Controller();
    auto *rules = qobject_cast<PluginSettingsForm *>(controller->rules());
    QVERIFY(rules->SetValue(QStringLiteral("seconds"), 200));

    QVERIFY(rules->Save());

    QCOMPARE(applied, QStringList{Rules});
}

void PluginSettingsControllerTests::openPluginDescribesThePage() {
    const auto controller = Controller();
    controller->OpenPlugin(Player);

    const auto page = controller->openPlugin();
    QCOMPARE(page.value(QStringLiteral("id")).toString(), Player);
    QCOMPARE(page.value(QStringLiteral("enabledLabel")).toString(), QStringLiteral("Open in the player"));
    QCOMPARE(page.value(QStringLiteral("enabledDescription")).toString(), QStringLiteral("Help of the switch"));
    QCOMPARE(page.value(QStringLiteral("hasAccount")), QVariant(false));
    QCOMPARE(Page(*controller).schemaId(), Player);

    controller->OpenPlugin(Stream);
    QCOMPARE(controller->openPlugin().value(QStringLiteral("hasAccount")), QVariant(true));
}

void PluginSettingsControllerTests::unknownPluginDoesNotOpenAPage() {
    const auto controller = Controller();

    controller->OpenPlugin(Rules);

    QVERIFY(controller->openPlugin().isEmpty());
}

void PluginSettingsControllerTests::accountStateHasAName_data() {
    QTest::addColumn<PluginAccountState>("state");
    QTest::newRow("disconnected") << PluginAccountState::Disconnected;
    QTest::newRow("connecting") << PluginAccountState::Connecting;
    QTest::newRow("connected") << PluginAccountState::Connected;
    QTest::newRow("needsLogin") << PluginAccountState::NeedsLogin;
    QTest::newRow("unavailable") << PluginAccountState::Unavailable;
}

void PluginSettingsControllerTests::accountStateHasAName() {
    QFETCH(PluginAccountState, state);
    account.currentState = state;
    const auto controller = StreamPage();

    QCOMPARE(controller->accountState(), QString::fromLatin1(QTest::currentDataTag()));
    QCOMPARE(controller->accountName(), QStringLiteral("Ana"));
    QCOMPARE(controller->accountMessage(), QStringLiteral("Reason"));
}

void PluginSettingsControllerTests::accountActionsReachTheAccount() {
    const auto controller = StreamPage();

    controller->Connect();
    controller->CancelConnect();
    controller->Disconnect();

    QCOMPARE(account.calls, (QStringList{QStringLiteral("connect"), QStringLiteral("cancel"), QStringLiteral("disconnect")}));
    QVERIFY(!Page(*controller).statusMessage().isEmpty());
}

void PluginSettingsControllerTests::failedDisconnectIsExplained() {
    const auto controller = StreamPage();
    account.disconnectError = QStringLiteral("store-unavailable");

    controller->Disconnect();

    QCOMPARE(Page(*controller).errorMessage(), QStringLiteral("store-unavailable"));
    QVERIFY(Page(*controller).statusMessage().isEmpty());
}

void PluginSettingsControllerTests::pluginWithoutAnAccountIgnoresAccountActions() {
    const auto controller = Controller();
    controller->OpenPlugin(Player);

    controller->Connect();
    controller->CancelConnect();
    controller->Disconnect();

    QCOMPARE(controller->accountState(), QStringLiteral("disconnected"));
    QVERIFY(controller->accountName().isEmpty());
    QVERIFY(Page(*controller).statusMessage().isEmpty());
}

void PluginSettingsControllerTests::openingAPageLoadsItsOptions_data() {
    QTest::addColumn<bool>("hasAccount");
    QTest::addColumn<PluginAccountState>("state");
    QTest::addColumn<bool>("loads");
    QTest::newRow("connected") << true << PluginAccountState::Connected << true;
    QTest::newRow("unavailable") << true << PluginAccountState::Unavailable << true;
    QTest::newRow("no account") << false << PluginAccountState::Disconnected << true;
    QTest::newRow("disconnected") << true << PluginAccountState::Disconnected << false;
    QTest::newRow("connecting") << true << PluginAccountState::Connecting << false;
    QTest::newRow("needs login") << true << PluginAccountState::NeedsLogin << false;
}

void PluginSettingsControllerTests::openingAPageLoadsItsOptions() {
    QFETCH(bool, hasAccount);
    QFETCH(PluginAccountState, state);
    QFETCH(bool, loads);
    Store(QStringLiteral("a"), QStringLiteral("1"));
    account.currentState = state;
    if (!hasAccount) stream->account = nullptr;

    const auto controller = StreamPage();

    QCOMPARE(RequestedKeys(), loads ? QStringList({Server, Users}) : QStringList());
    QCOMPARE(Remote(*controller, Server).value(QStringLiteral("state")).toString(),
             loads ? QStringLiteral("loading") : QStringLiteral("waiting"));
    if (!loads) {
        QVERIFY(!Remote(*controller, Server).value(QStringLiteral("message")).toString().isEmpty());
        return;
    }
    QCOMPARE(options.requests.last().values.value(Server).toString(), QStringLiteral("a"));
    Answer(Server, Servers);
    Answer(Users, People);
    QCOMPARE(Remote(*controller, Server).value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
    QCOMPARE(Remote(*controller, Users).value(QStringLiteral("items")).toList().size(), 2);
    QCOMPARE(Selected(*controller, Server), QStringList{QStringLiteral("a")});
    QCOMPARE(Selected(*controller, Users), QStringList{QStringLiteral("1")});
}

void PluginSettingsControllerTests::optionsWaitForTheParentField() {
    const auto controller = StreamPage();

    QCOMPARE(RequestedKeys(), QStringList{Server});
    QCOMPARE(Remote(*controller, Users).value(QStringLiteral("state")).toString(), QStringLiteral("waiting"));
    QVERIFY(Remote(*controller, Users).value(QStringLiteral("message")).toString().contains(QStringLiteral("Server")));
}

void PluginSettingsControllerTests::connectingTheAccountLoadsTheOptions() {
    account.currentState = PluginAccountState::Connecting;
    const auto controller = StreamPage();
    QVERIFY(options.requests.isEmpty());

    account.currentState = PluginAccountState::Connected;
    stream->ReportStatus({});
    stream->ReportStatus({});

    QCOMPARE(RequestedKeys(), QStringList{Server});
}

void PluginSettingsControllerTests::losingTheAccountDropsTheOptions() {
    const auto controller = StreamPage();
    Answer(Server, Servers);

    account.currentState = PluginAccountState::Disconnected;
    stream->ReportStatus({});

    QCOMPARE(Remote(*controller, Server).value(QStringLiteral("state")).toString(), QStringLiteral("waiting"));
    QVERIFY(Remote(*controller, Server).value(QStringLiteral("items")).toList().isEmpty());
}

void PluginSettingsControllerTests::changingTheParentReloadsTheDependentOptions() {
    Store(QStringLiteral("a"), QStringLiteral("1"));
    const auto controller = StreamPage();
    Answer(Server, Servers);
    Answer(Users, People);

    controller->SetOptionSelected(Server, QStringLiteral("b"), true);

    QCOMPARE(RequestedKeys(), QStringList{Users});
    QCOMPARE(options.requests.first().values.value(Server).toString(), QStringLiteral("b"));
    QCOMPARE(Selected(*controller, Server), QStringList{QStringLiteral("b")});
    Answer(Users, People);
    QVERIFY(Selected(*controller, Users).isEmpty());
    QVERIFY(Page(*controller).dirty());
    QVERIFY(applied.isEmpty());
}

void PluginSettingsControllerTests::choosingTheSameParentLoadsNothing() {
    Store(QStringLiteral("a"), QStringLiteral("1"));
    const auto controller = StreamPage();
    Answer(Server, Servers);
    Answer(Users, People);

    controller->SetOptionSelected(Server, QStringLiteral("a"), true);

    QVERIFY(options.requests.isEmpty());
    QCOMPARE(Selected(*controller, Users), QStringList{QStringLiteral("1")});
}

void PluginSettingsControllerTests::lateAnswersAreIgnored_data() {
    QTest::addColumn<QString>("meanwhile");
    for (const auto *row : {"page closed", "other plugin", "same page reopened", "parent changed", "destroyed"}) {
        QTest::newRow(row) << QString::fromLatin1(row);
    }
}

void PluginSettingsControllerTests::lateAnswersAreIgnored() {
    QFETCH(QString, meanwhile);
    Store(QStringLiteral("a"), QStringLiteral("1"));
    auto controller = StreamPage();
    const auto late = options.requests.last();
    QCOMPARE(late.key, Users);
    if (meanwhile == QStringLiteral("page closed")) controller->ClosePlugin();
    if (meanwhile == QStringLiteral("other plugin")) controller->OpenPlugin(Player);
    if (meanwhile == QStringLiteral("same page reopened")) controller->OpenPlugin(Stream);
    if (meanwhile == QStringLiteral("parent changed")) controller->SetOptionSelected(Server, QStringLiteral("b"), true);
    if (meanwhile == QStringLiteral("destroyed")) controller.reset();

    late.completion(People);

    if (controller) {
        QVERIFY(Remote(*controller, Users).value(QStringLiteral("state")).toString() != QStringLiteral("ready"));
        QVERIFY(Page(*controller).errorMessage().isEmpty());
    }
}

void PluginSettingsControllerTests::failedOptionsKeepTheSavedValueAndCanBeRetried() {
    Store(QStringLiteral("a"), QStringLiteral("1"));
    const auto controller = StreamPage();

    Answer(Server, {.succeeded = false, .options = {}, .safeMessage = QStringLiteral("Service is down")});

    QCOMPARE(Remote(*controller, Server).value(QStringLiteral("state")).toString(), QStringLiteral("failed"));
    QCOMPARE(Remote(*controller, Server).value(QStringLiteral("message")).toString(), QStringLiteral("Service is down"));
    QCOMPARE(settings->values(Stream).value(Server).toString(), QStringLiteral("a"));
    QVERIFY(!Page(*controller).dirty());

    controller->LoadOptions(Server);
    Answer(Server, Servers);
    QCOMPARE(Selected(*controller, Server), QStringList{QStringLiteral("a")});
}

void PluginSettingsControllerTests::selectingUsersAddsAndRemovesIds() {
    Store(QStringLiteral("a"), {});
    const auto controller = StreamPage();
    Answer(Users, People);

    controller->SetOptionSelected(Users, QStringLiteral("7"), true);
    controller->SetOptionSelected(Users, QStringLiteral("1"), true);
    controller->SetOptionSelected(Users, QStringLiteral("1"), true);
    QCOMPARE(settings->values(Stream).value(Users).toString(), QStringLiteral("7,1"));

    controller->SetOptionSelected(Users, QStringLiteral("7"), false);
    QCOMPARE(Selected(*controller, Users), QStringList{QStringLiteral("1")});
}

void PluginSettingsControllerTests::savedOptionMissingFromTheListStaysSelected() {
    Store(QStringLiteral("old"), QStringLiteral("99"));
    const auto controller = StreamPage();
    Answer(Server, Servers);
    Answer(Users, People);
    QCOMPARE(Selected(*controller, Server), QStringList{QStringLiteral("old!")});
    QCOMPARE(Selected(*controller, Users), QStringList{QStringLiteral("99!")});

    controller->SetOptionSelected(Users, QStringLiteral("1"), true);

    QCOMPARE(settings->values(Stream).value(Users).toString(), QStringLiteral("99,1"));
    controller->SetOptionSelected(Users, QStringLiteral("99"), false);
    QCOMPARE(Selected(*controller, Users), QStringList{QStringLiteral("1")});
}

void PluginSettingsControllerTests::discardRestoresTheServerAndItsUsers() {
    Store(QStringLiteral("a"), QStringLiteral("1"));
    const auto controller = StreamPage();
    Answer(Server, Servers);
    Answer(Users, People);
    controller->SetOptionSelected(Server, QStringLiteral("b"), true);
    options.requests.clear();

    Page(*controller).Discard();

    QCOMPARE(Selected(*controller, Server), QStringList{QStringLiteral("a")});
    QCOMPARE(RequestedKeys(), QStringList{Users});
    QCOMPARE(options.requests.first().values.value(Server).toString(), QStringLiteral("a"));
    Answer(Users, People);
    QCOMPARE(Selected(*controller, Users), QStringList{QStringLiteral("1")});
}

void PluginSettingsControllerTests::connectionTestShowsItsResult() {
    const auto controller = Controller();
    controller->OpenPlugin(Player);
    player->testResult = {.succeeded = false, .safeMessage = QStringLiteral("not found")};
    controller->TestConnection();
    QCOMPARE(Page(*controller).errorMessage(), QStringLiteral("not found"));

    player->testResult = {.succeeded = true, .safeMessage = QStringLiteral("fine")};
    controller->TestConnection();

    QCOMPARE(Page(*controller).statusMessage(), QStringLiteral("fine"));
    QVERIFY(Page(*controller).errorMessage().isEmpty());
    QVERIFY(!controller->busy());
}

void PluginSettingsControllerTests::testResultOfAClosedPageIsDropped() {
    const auto controller = Controller();
    player->holdTests = true;
    controller->OpenPlugin(Player);
    controller->TestConnection();
    QVERIFY(controller->busy());

    controller->OpenPlugin(Stream);
    QVERIFY(!controller->busy());
    player->heldTests.takeFirst()({.succeeded = false, .safeMessage = QStringLiteral("late")});

    QVERIFY(Page(*controller).errorMessage().isEmpty());
}

void PluginSettingsControllerTests::controllerCanBeDestroyedBeforeTheRegistry() {
    player->holdTests = true;
    auto controller = Controller();
    controller->OpenPlugin(Player);
    controller->TestConnection();

    controller.reset();

    player->ReportStatus({PluginStatusKind::Unavailable, QStringLiteral("Down")});
    player->heldTests.takeFirst()({.succeeded = true, .safeMessage = QStringLiteral("late")});
}

QTEST_MAIN(PluginSettingsControllerTests)
#include "PluginSettingsControllerTests.moc"
