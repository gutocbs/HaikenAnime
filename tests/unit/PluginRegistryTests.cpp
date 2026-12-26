#include <QtTest>

#include "../../src/application/recognition/PluginRegistry.h"

namespace {
class NamedPlugin final : public IPlaybackPlugin {
public:
    explicit NamedPlugin(QString pluginId) : pluginId_(std::move(pluginId)) {}
    [[nodiscard]] QString Id() const override { return pluginId_; }
    [[nodiscard]] QString DisplayName() const override { return pluginId_; }
    [[nodiscard]] PluginCapabilities Capabilities() const override { return {}; }
    [[nodiscard]] PluginSettingsSchema SettingsSchema() const override { return {.pluginId = pluginId_}; }
    void Observe(IPlaybackObserver &) override {}
    void TestConnection(std::function<void(const ConnectionTestResult &)> completion) override { completion({}); }
    void Stop() override {}

private:
    QString pluginId_;
};
}

class PluginRegistryTests final : public QObject {
    Q_OBJECT

private slots:
    void registersPluginsInOrder();
    void findsPluginById();
    void rejectsDuplicateIds();
    void rejectsNullAndBlankIds();
};

void PluginRegistryTests::registersPluginsInOrder() {
    PluginRegistry registry;

    QVERIFY(registry.registerPlugin(std::make_unique<NamedPlugin>(QStringLiteral("mpv"))));
    QVERIFY(registry.registerPlugin(std::make_unique<NamedPlugin>(QStringLiteral("plex"))));

    QCOMPARE(registry.plugins().size(), 2);
    QCOMPARE(registry.plugins().at(0)->Id(), QStringLiteral("mpv"));
    QCOMPARE(registry.plugins().at(1)->Id(), QStringLiteral("plex"));
}

void PluginRegistryTests::findsPluginById() {
    PluginRegistry registry;
    QVERIFY(registry.registerPlugin(std::make_unique<NamedPlugin>(QStringLiteral("plex"))));

    QVERIFY(registry.plugin(QStringLiteral("plex")) != nullptr);
    QCOMPARE(registry.plugin(QStringLiteral("plex"))->Id(), QStringLiteral("plex"));
    QVERIFY(registry.plugin(QStringLiteral("crunchyroll")) == nullptr);
}

void PluginRegistryTests::rejectsDuplicateIds() {
    PluginRegistry registry;
    QVERIFY(registry.registerPlugin(std::make_unique<NamedPlugin>(QStringLiteral("plex"))));

    QVERIFY(!registry.registerPlugin(std::make_unique<NamedPlugin>(QStringLiteral("plex"))));

    QCOMPARE(registry.plugins().size(), 1);
}

void PluginRegistryTests::rejectsNullAndBlankIds() {
    PluginRegistry registry;

    QVERIFY(!registry.registerPlugin(nullptr));
    QVERIFY(!registry.registerPlugin(std::make_unique<NamedPlugin>(QStringLiteral(" "))));

    QVERIFY(registry.plugins().isEmpty());
}

QTEST_MAIN(PluginRegistryTests)
#include "PluginRegistryTests.moc"
