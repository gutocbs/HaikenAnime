#include <QSignalSpy>
#include <QtTest>

#include "../../src/presentation/settings/PluginSettingsForm.h"
#include "PluginTestSupport.h"

namespace {
const auto Player = QStringLiteral("player");
const auto Rules = QStringLiteral("rules");
const auto Broken = QStringLiteral("broken");

PluginSettingsSchema PlayerSchema() {
    return {.pluginId = Player,
            .displayName = QStringLiteral("Player"),
            .fields = {{.key = PluginEnabledKey, .type = PluginSettingType::Boolean, .label = QStringLiteral("Enabled"),
                        .defaultValue = true},
                       {.key = QStringLiteral("path"), .type = PluginSettingType::Text, .label = QStringLiteral("Path"),
                        .required = true, .defaultValue = QStringLiteral("mpv")},
                       {.key = QStringLiteral("quality"), .type = PluginSettingType::Selection,
                        .label = QStringLiteral("Quality"), .defaultValue = QStringLiteral("auto"),
                        .options = {{QStringLiteral("auto"), QStringLiteral("Auto")}}},
                       {.key = QStringLiteral("seconds"), .type = PluginSettingType::Number,
                        .label = QStringLiteral("Seconds"), .defaultValue = 180, .minimum = 30, .maximum = 3600},
                       {.key = QStringLiteral("apiKey"), .type = PluginSettingType::Secret, .label = QStringLiteral("Key")},
                       {.key = QStringLiteral("server"), .type = PluginSettingType::RemoteSelection,
                        .label = QStringLiteral("Server")},
                       {.key = QStringLiteral("users"), .type = PluginSettingType::RemoteMultiSelection,
                        .label = QStringLiteral("Users"), .dependsOn = QStringLiteral("server")}}};
}

PluginSettingsSchema NumberSchema(const QString &id) {
    return {.pluginId = id,
            .displayName = id,
            .fields = {{.key = QStringLiteral("seconds"), .type = PluginSettingType::Number,
                        .label = QStringLiteral("Seconds"), .defaultValue = 180, .minimum = 30, .maximum = 3600}}};
}
}

class PluginSettingsFormTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void withoutASchemaIsEmpty();
    void exposesTypedFields();
    void enabledIsNotAField();
    void secretIsMaskedAndNeverEchoed();
    void clearingASecretIsReported();
    void invalidValueIsRejectedWithMessage();
    void saveReportsMissingRequiredFields();
    void saveClearsDirtyAndNamesTheSchema();
    void failedSaveKeepsTheDraft();
    void discardRestoresSavedValues();
    void discardReportsTheRestoredKeys();
    void changingAFieldReportsTheClearedOnesToo();
    void repeatedValueReportsNoChange();
    void twoFormsKeepSeparateDraftsAndMessages();
    void changingTheSchemaForgetsTheMessages();
    void unreadableSchemaIsReadOnly();

private:
    std::unique_ptr<PluginSettingsForm> Form(const QString &schemaId = Player);
    static QVariantMap Field(const PluginSettingsForm &form, const QString &key);

    MemoryPluginSettings repository;
    MemoryPluginSecrets secrets;
    std::unique_ptr<PluginSettingsService> settings;
    QStringList saved;
};

void PluginSettingsFormTests::init() {
    repository = MemoryPluginSettings();
    secrets = MemoryPluginSecrets();
    repository.unreadable = {Broken};
    saved.clear();
    settings = std::make_unique<PluginSettingsService>(repository, secrets);
    QString error;
    QVERIFY(settings->registerSchema(PlayerSchema(), error));
    QVERIFY(settings->registerSchema(NumberSchema(Rules), error));
    QVERIFY(!settings->registerSchema(NumberSchema(Broken), error));
}

std::unique_ptr<PluginSettingsForm> PluginSettingsFormTests::Form(const QString &schemaId) {
    auto form = std::make_unique<PluginSettingsForm>(*settings, [this](const QString &id) { saved.append(id); });
    form->SetSchema(schemaId);
    return form;
}

QVariantMap PluginSettingsFormTests::Field(const PluginSettingsForm &form, const QString &key) {
    for (const auto &field : form.fields()) {
        if (field.toMap().value(QStringLiteral("key")) == key) return field.toMap();
    }
    return {};
}

void PluginSettingsFormTests::withoutASchemaIsEmpty() {
    const auto form = Form({});

    QVERIFY(form->fields().isEmpty());
    QVERIFY(!form->dirty());
    QVERIFY(!form->readOnly());
}

void PluginSettingsFormTests::exposesTypedFields() {
    const auto form = Form();

    const auto path = Field(*form, QStringLiteral("path"));
    QCOMPARE(path.value(QStringLiteral("type")).toString(), QStringLiteral("text"));
    QVERIFY(path.value(QStringLiteral("required")).toBool());
    QCOMPARE(path.value(QStringLiteral("value")).toString(), QStringLiteral("mpv"));
    const auto quality = Field(*form, QStringLiteral("quality"));
    QCOMPARE(quality.value(QStringLiteral("type")).toString(), QStringLiteral("selection"));
    QCOMPARE(quality.value(QStringLiteral("options")).toList().size(), 1);
    const auto seconds = Field(*form, QStringLiteral("seconds"));
    QCOMPARE(seconds.value(QStringLiteral("type")).toString(), QStringLiteral("number"));
    QCOMPARE(seconds.value(QStringLiteral("minimum")).toDouble(), 30.0);
    QCOMPARE(seconds.value(QStringLiteral("maximum")).toDouble(), 3600.0);
    QCOMPARE(Field(*form, QStringLiteral("server")).value(QStringLiteral("type")).toString(),
             QStringLiteral("remoteSelection"));
    const auto users = Field(*form, QStringLiteral("users"));
    QCOMPARE(users.value(QStringLiteral("type")).toString(), QStringLiteral("remoteMultiSelection"));
    QCOMPARE(users.value(QStringLiteral("dependsOn")).toString(), QStringLiteral("server"));
}

void PluginSettingsFormTests::enabledIsNotAField() {
    const auto form = Form();

    QVERIFY(Field(*form, PluginEnabledKey).isEmpty());
    QCOMPARE(form->fields().size(), PlayerSchema().fields.size() - 1);
}

void PluginSettingsFormTests::secretIsMaskedAndNeverEchoed() {
    const auto form = Form();

    QVERIFY(form->SetValue(QStringLiteral("apiKey"), QStringLiteral("typed-secret")));

    const auto field = Field(*form, QStringLiteral("apiKey"));
    QCOMPARE(field.value(QStringLiteral("value")).toString(), PluginSettingsService::secretMask());
    QVERIFY(field.value(QStringLiteral("hasSecret")).toBool());
    for (const auto &entry : form->fields()) {
        for (const auto &value : entry.toMap()) QVERIFY(value.toString() != QStringLiteral("typed-secret"));
    }
}

void PluginSettingsFormTests::clearingASecretIsReported() {
    const auto form = Form();
    QVERIFY(form->SetValue(QStringLiteral("apiKey"), QStringLiteral("typed-secret")));
    QVERIFY(form->Save());

    QVERIFY(form->ClearSecret(QStringLiteral("apiKey")));

    QVERIFY(!Field(*form, QStringLiteral("apiKey")).value(QStringLiteral("hasSecret")).toBool());
    QVERIFY(!form->statusMessage().isEmpty());
}

void PluginSettingsFormTests::invalidValueIsRejectedWithMessage() {
    const auto form = Form();
    QSignalSpy changed(form.get(), &PluginSettingsForm::changed);

    QVERIFY(!form->SetValue(QStringLiteral("seconds"), 5));

    QVERIFY(!form->errorMessage().isEmpty());
    QVERIFY(!form->dirty());
    QVERIFY(changed.count() > 0);
}

void PluginSettingsFormTests::saveReportsMissingRequiredFields() {
    const auto form = Form();
    QVERIFY(form->SetValue(QStringLiteral("path"), QStringLiteral("  ")));

    QVERIFY(!form->Save());

    QVERIFY(form->errorMessage().contains(QStringLiteral("path")));
    QVERIFY(form->dirty());
    QVERIFY(saved.isEmpty());
}

void PluginSettingsFormTests::saveClearsDirtyAndNamesTheSchema() {
    const auto form = Form();
    QVERIFY(form->SetValue(QStringLiteral("seconds"), 200));
    QVERIFY(form->dirty());

    QVERIFY(form->Save());

    QVERIFY(!form->dirty());
    QCOMPARE(saved, QStringList{Player});
    QCOMPARE(repository.stored.value(Player).value(QStringLiteral("seconds")).toInt(), 200);
    QVERIFY(!form->statusMessage().isEmpty());
}

void PluginSettingsFormTests::failedSaveKeepsTheDraft() {
    const auto form = Form();
    QVERIFY(form->SetValue(QStringLiteral("seconds"), 200));
    repository.failWrites = true;

    QVERIFY(!form->Save());

    QVERIFY(form->dirty());
    QVERIFY(!form->errorMessage().isEmpty());
    QVERIFY(saved.isEmpty());
}

void PluginSettingsFormTests::discardRestoresSavedValues() {
    const auto form = Form();
    QVERIFY(form->SetValue(QStringLiteral("seconds"), 200));

    form->Discard();

    QVERIFY(!form->dirty());
    QCOMPARE(Field(*form, QStringLiteral("seconds")).value(QStringLiteral("value")).toInt(), 180);
}

void PluginSettingsFormTests::discardReportsTheRestoredKeys() {
    const auto form = Form();
    QVERIFY(form->SetValue(QStringLiteral("seconds"), 200));
    QSignalSpy keys(form.get(), &PluginSettingsForm::valueChanged);

    form->Discard();
    form->Discard();

    QCOMPARE(keys.count(), 1);
    QCOMPARE(keys.first().first().toString(), QStringLiteral("seconds"));
}

void PluginSettingsFormTests::changingAFieldReportsTheClearedOnesToo() {
    const auto form = Form();
    QVERIFY(form->SetValue(QStringLiteral("server"), QStringLiteral("a")));
    QVERIFY(form->SetValue(QStringLiteral("users"), QStringLiteral("1,2")));
    QSignalSpy keys(form.get(), &PluginSettingsForm::valueChanged);

    QVERIFY(form->SetValue(QStringLiteral("server"), QStringLiteral("b")));

    QStringList changed;
    for (const auto &arguments : keys) changed.append(arguments.first().toString());
    QCOMPARE(changed, (QStringList{QStringLiteral("server"), QStringLiteral("users")}));
}

void PluginSettingsFormTests::repeatedValueReportsNoChange() {
    const auto form = Form();
    QVERIFY(form->SetValue(QStringLiteral("server"), QStringLiteral("a")));
    QSignalSpy keys(form.get(), &PluginSettingsForm::valueChanged);

    QVERIFY(form->SetValue(QStringLiteral("server"), QStringLiteral("a")));

    QCOMPARE(keys.count(), 0);
}

void PluginSettingsFormTests::twoFormsKeepSeparateDraftsAndMessages() {
    const auto player = Form();
    const auto rules = Form(Rules);
    QVERIFY(player->SetValue(QStringLiteral("seconds"), 200));
    QVERIFY(!rules->SetValue(QStringLiteral("seconds"), 1));

    QVERIFY(player->errorMessage().isEmpty());
    QVERIFY(!rules->dirty());
    QVERIFY(rules->SetValue(QStringLiteral("seconds"), 300));
    QVERIFY(rules->Save());

    QVERIFY(player->dirty());
    QVERIFY(player->statusMessage().isEmpty());
    QCOMPARE(saved, QStringList{Rules});
}

void PluginSettingsFormTests::changingTheSchemaForgetsTheMessages() {
    const auto form = Form();
    form->ShowMessages(QStringLiteral("failed"), {});
    QCOMPARE(form->errorMessage(), QStringLiteral("failed"));

    form->SetSchema(Rules);

    QVERIFY(form->errorMessage().isEmpty());
    QCOMPARE(form->fields().size(), 1);
}

void PluginSettingsFormTests::unreadableSchemaIsReadOnly() {
    const auto form = Form(Broken);

    QVERIFY(form->readOnly());
    // Showing defaults would look like the saved values.
    QVERIFY(form->fields().isEmpty());
    QVERIFY(!form->SetValue(QStringLiteral("seconds"), 200));
    QVERIFY(!form->Save());
    QVERIFY(!form->dirty());
    QVERIFY(saved.isEmpty());
}

QTEST_MAIN(PluginSettingsFormTests)
#include "PluginSettingsFormTests.moc"
