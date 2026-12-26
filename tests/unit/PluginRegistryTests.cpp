#include <QtTest>

#include "../../src/application/recognition/PluginRegistry.h"
#include "PluginTestSupport.h"

class PluginRegistryTests final : public QObject {
    Q_OBJECT

private slots:
    void registersPluginsInOrder();
    void findsPluginById();
    void rejectsDuplicateIds();
    void rejectsNullAndBlankIds();
    void rejectsPluginsWithoutASwitch();
    void displayNameFallsBackToTheId();
    void statusChangesNameThePlugin();
    void statusLogShowsOnlyChangesOfState();
};

void PluginRegistryTests::registersPluginsInOrder() {
    PluginRegistry registry;

    QVERIFY(registry.registerPlugin(std::make_unique<FakePlugin>(QStringLiteral("mpv"))));
    QVERIFY(registry.registerPlugin(std::make_unique<FakePlugin>(QStringLiteral("plex"))));

    QCOMPARE(registry.plugins().size(), 2);
    QCOMPARE(registry.plugins().at(0)->Id(), QStringLiteral("mpv"));
    QCOMPARE(registry.plugins().at(1)->Id(), QStringLiteral("plex"));
}

void PluginRegistryTests::findsPluginById() {
    PluginRegistry registry;
    QVERIFY(registry.registerPlugin(std::make_unique<FakePlugin>(QStringLiteral("plex"))));

    QVERIFY(registry.plugin(QStringLiteral("plex")) != nullptr);
    QCOMPARE(registry.plugin(QStringLiteral("plex"))->Id(), QStringLiteral("plex"));
    QVERIFY(registry.plugin(QStringLiteral("crunchyroll")) == nullptr);
}

void PluginRegistryTests::rejectsDuplicateIds() {
    PluginRegistry registry;
    QVERIFY(registry.registerPlugin(std::make_unique<FakePlugin>(QStringLiteral("plex"))));

    QVERIFY(!registry.registerPlugin(std::make_unique<FakePlugin>(QStringLiteral("plex"))));

    QCOMPARE(registry.plugins().size(), 1);
}

void PluginRegistryTests::rejectsNullAndBlankIds() {
    PluginRegistry registry;

    QVERIFY(!registry.registerPlugin(nullptr));
    QVERIFY(!registry.registerPlugin(std::make_unique<FakePlugin>(QStringLiteral(" "))));

    QVERIFY(registry.plugins().isEmpty());
}

void PluginRegistryTests::rejectsPluginsWithoutASwitch() {
    PluginRegistry registry;
    auto missing = std::make_unique<FakePlugin>(QStringLiteral("plex"));
    missing->schema.fields.clear();
    auto text = std::make_unique<FakePlugin>(QStringLiteral("plex"));
    text->schema.fields.first().type = PluginSettingType::Text;

    QVERIFY(!registry.registerPlugin(std::move(missing)));
    QVERIFY(!registry.registerPlugin(std::move(text)));

    QVERIFY(registry.plugins().isEmpty());
}

void PluginRegistryTests::displayNameFallsBackToTheId() {
    PluginRegistry registry;
    auto plugin = std::make_unique<FakePlugin>(QStringLiteral("plex"));
    plugin->schema.displayName = QStringLiteral("Plex");
    QVERIFY(registry.registerPlugin(std::move(plugin)));

    QCOMPARE(registry.DisplayName(QStringLiteral("plex")), QStringLiteral("Plex"));
    QCOMPARE(registry.DisplayName(QStringLiteral("removed-plugin")), QStringLiteral("removed-plugin"));
}

void PluginRegistryTests::statusChangesNameThePlugin() {
    PluginRegistry registry;
    QStringList changed;
    registry.SetStatusChangedCallback([&changed](const QString &id) { changed.append(id); });
    auto plugin = std::make_unique<FakePlugin>(QStringLiteral("plex"));
    auto *plex = plugin.get();
    QVERIFY(registry.registerPlugin(std::move(plugin)));
    QVERIFY(registry.registerPlugin(std::make_unique<FakePlugin>(QStringLiteral("mpv"))));

    plex->ReportStatus({PluginStatusKind::Connecting, QStringLiteral("Connecting")});
    plex->ReportStatus({PluginStatusKind::Connecting, QStringLiteral("Waiting")});

    QCOMPARE(changed, (QStringList{QStringLiteral("plex"), QStringLiteral("plex")}));
}

void PluginRegistryTests::statusLogShowsOnlyChangesOfState() {
    PluginRegistry registry;
    QStringList log;
    registry.SetStatusLog([&log](const QString &line) { log.append(line); });
    auto plugin = std::make_unique<FakePlugin>(QStringLiteral("plex"));
    auto *plex = plugin.get();
    QVERIFY(registry.registerPlugin(std::move(plugin)));

    plex->ReportStatus({PluginStatusKind::ActionNeeded, QStringLiteral("Choose a server")});
    plex->ReportStatus({PluginStatusKind::ActionNeeded, QStringLiteral("Choose the users")});
    plex->ReportStatus({PluginStatusKind::Ready, QStringLiteral("Connected to Private Server")});
    plex->SetEnabled(false);

    QCOMPARE(log, (QStringList{QStringLiteral("Plugin status: id=plex enabled=yes state=action-needed"),
                               QStringLiteral("Plugin status: id=plex enabled=yes state=ready"),
                               QStringLiteral("Plugin status: id=plex enabled=no state=ready")}));
}

QTEST_MAIN(PluginRegistryTests)
#include "PluginRegistryTests.moc"
