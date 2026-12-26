#include <QCoreApplication>
#include <QDir>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QtTest>

#include "../../src/app/TranslationLoader.h"

#include <memory>

class TranslationLoaderTests final : public QObject {
    Q_OBJECT

private slots:
    void installsPortugueseCatalog();
    void installsEnglishCatalog();
    void installsEnglishCatalogBeforeQmlComponentCreation();
    void invalidKeyFallsBackToPortuguese();
    void missingCatalogReportsErrorAndKeepsDefaultLanguage();
    void recognitionSettingsAreTranslatedToPortuguese();
    void pluginTextsAreTranslatedToPortuguese_data();
    void pluginTextsAreTranslatedToPortuguese();
};

void TranslationLoaderTests::installsPortugueseCatalog() {
    QString error;
    QVERIFY2(TranslationLoader::Install(*QCoreApplication::instance(), QStringLiteral("pt-BR"), error),
             qPrintable(error));
    QVERIFY(error.isEmpty());
    QCOMPARE(QCoreApplication::translate("SettingsController", "Alterações salvas."),
             QStringLiteral("Alterações salvas."));
}

void TranslationLoaderTests::installsEnglishCatalog() {
    QString error;
    QVERIFY2(TranslationLoader::Install(*QCoreApplication::instance(), QStringLiteral("en"), error),
             qPrintable(error));
    QVERIFY(error.isEmpty());
    QCOMPARE(QCoreApplication::translate("SettingsController", "Alterações salvas."),
             QStringLiteral("Changes saved."));
    QCOMPARE(QCoreApplication::translate("SettingsController", "Inglês"),
             QStringLiteral("English"));
    QCOMPARE(QCoreApplication::translate(
                 "SettingsController",
                 "Reinicie o aplicativo para aplicar as preferências de aparência selecionadas."),
             QStringLiteral("Restart the application to apply the selected appearance preferences."));
}

void TranslationLoaderTests::installsEnglishCatalogBeforeQmlComponentCreation() {
    QString error;
    QVERIFY2(TranslationLoader::Install(*QCoreApplication::instance(), QStringLiteral("en"), error),
             qPrintable(error));

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData("import QtQml\n"
                      "QtObject { property string text: qsTranslate(\"SettingsController\", "
                      "\"Altera\303\247\303\265es salvas.\") }",
                      QUrl());
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    QCOMPARE(root->property("text").toString(), QStringLiteral("Changes saved."));
}

void TranslationLoaderTests::invalidKeyFallsBackToPortuguese() {
    QString error;
    QVERIFY2(TranslationLoader::Install(*QCoreApplication::instance(), QStringLiteral("obsolete"), error),
             qPrintable(error));
    QVERIFY(error.isEmpty());
    QCOMPARE(QCoreApplication::translate("SettingsController", "Alterações salvas."),
             QStringLiteral("Alterações salvas."));
}

void TranslationLoaderTests::missingCatalogReportsErrorAndKeepsDefaultLanguage() {
    const auto originalOverride = qgetenv("HAIKENANIME_TRANSLATIONS_DIR");
    qputenv("HAIKENANIME_TRANSLATIONS_DIR", QDir::tempPath().toUtf8() + "/missing-haikenanime-catalogs");
    QString error;
    QVERIFY(!TranslationLoader::Install(*QCoreApplication::instance(), QStringLiteral("en"), error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(QCoreApplication::translate("SettingsController", "Alterações salvas."),
             QStringLiteral("Alterações salvas."));
    if (originalOverride.isNull()) qunsetenv("HAIKENANIME_TRANSLATIONS_DIR");
    else qputenv("HAIKENANIME_TRANSLATIONS_DIR", originalOverride);
}

void TranslationLoaderTests::recognitionSettingsAreTranslatedToPortuguese() {
    QString error;
    QVERIFY2(TranslationLoader::Install(*QCoreApplication::instance(), QStringLiteral("pt-BR"), error),
             qPrintable(error));

    QCOMPARE(QCoreApplication::translate("RecognitionComposition", "Movies and single-episode titles (%)"),
             QStringLiteral("Filmes e obras de 1 episódio (%)"));
    QCOMPARE(QCoreApplication::translate("RecognitionComposition", "Series episodes (%)"),
             QStringLiteral("Episódios de séries (%)"));
}

void TranslationLoaderTests::pluginTextsAreTranslatedToPortuguese_data() {
    QTest::addColumn<QByteArray>("context");
    QTest::addColumn<QByteArray>("source");
    QTest::addColumn<QString>("expected");
    QTest::newRow("plex") << QByteArray("PlexPlugin") << QByteArray("Choose a server") << QStringLiteral("Escolha um servidor");
    QTest::newRow("plex login") << QByteArray("PlexAuthentication") << QByteArray("Connected to Plex.")
                                << QStringLiteral("Conectado ao Plex.");
    QTest::newRow("crunchyroll") << QByteArray("CrunchyrollPlugin") << QByteArray("Connect your account")
                                 << QStringLiteral("Conecte sua conta");
    QTest::newRow("mpv") << QByteArray("MpvPlugin") << QByteArray("Ready") << QStringLiteral("Pronto");
    QTest::newRow("list") << QByteArray("PluginSettingsController") << QByteArray("Off") << QStringLiteral("Desligado");
}

void TranslationLoaderTests::pluginTextsAreTranslatedToPortuguese() {
    QFETCH(QByteArray, context);
    QFETCH(QByteArray, source);
    QString error;
    QVERIFY2(TranslationLoader::Install(*QCoreApplication::instance(), QStringLiteral("pt-BR"), error),
             qPrintable(error));

    QTEST(QCoreApplication::translate(context.constData(), source.constData()), "expected");
}

QTEST_GUILESS_MAIN(TranslationLoaderTests)
#include "TranslationLoaderTests.moc"
