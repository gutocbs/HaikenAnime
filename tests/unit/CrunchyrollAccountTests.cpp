#include <QtTest>

#include <memory>

#include "../../src/infrastructure/recognition/crunchyroll/CrunchyrollAccount.h"
#include "CrunchyrollTestSupport.h"

namespace {
const auto StoredKey = QStringLiteral("crunchyroll/session");

struct Fixture {
    Fixture() { Open(); }

    /// A new account over the same stored secrets, as when the application starts again.
    void Open() {
        account = std::make_unique<CrunchyrollAccount>(bridge, secrets,
                                                       [this](const QString &line) { warnings.append(line); });
        account->SetSessionCallbacks([this] { ++connected; }, [this] { ++disconnected; });
    }
    void Login(const CrunchyrollLogin &login = LoginFor()) {
        account->ConnectAccount();
        bridge.AnswerLogin(CrunchyrollError::None, login);
    }
    void Resume() {
        account->Resume([this](const CrunchyrollError error) { resumed.append(error); });
    }
    [[nodiscard]] QString Stored() const { return secrets.values.value(StoredKey); }

    FakeCrunchyrollBridge bridge;
    MemorySecretStore secrets;
    std::unique_ptr<CrunchyrollAccount> account;
    QList<CrunchyrollError> resumed;
    QStringList warnings;
    int connected = 0;
    int disconnected = 0;
};
}

class CrunchyrollAccountTests final : public QObject {
    Q_OBJECT

private slots:
    void loginStoresOneSecretWithTheProfile();
    void unfinishedLoginKeepsThePreviousSession_data();
    void unfinishedLoginKeepsThePreviousSession();
    void unsavedLoginGoesBackToThePreviousSession();
    void secondConnectOpensNoSecondWindow();
    void cancelClosesTheWindow();
    void disconnectDuringLoginIgnoresItsResult();
    void resumeUsesTheSavedSession();
    void resumeWithoutSessionNeedsNoBridge();
    void resumeWithAnotherProfileNeedsLogin();
    void networkFailureKeepsTheSecret();
    void resumeIsIgnoredAfterAnotherLogin();
    void changedTokenIsStored();
    void sameTokenIsNotRewritten();
    void updateAfterDisconnectIsIgnored();
    void disconnectClearsTheSecret();
    void failedDisconnectKeepsTheAccount();
    void corruptedSecretNeedsLogin();
    void storeFailuresAreLoggedWithoutSecrets();
    void unsavedResumeKeepsTheNewToken();
    void marksChangeTheVisibleState();
    void messagesNeverContainSecrets();
};

void CrunchyrollAccountTests::loginStoresOneSecretWithTheProfile() {
    Fixture fixture;
    int changes = 0;
    fixture.account->SetChangedCallback([&] { ++changes; });
    QCOMPARE(fixture.account->State(), PluginAccountState::Disconnected);

    fixture.account->ConnectAccount();
    QCOMPARE(fixture.account->State(), PluginAccountState::Connecting);
    QVERIFY(!fixture.account->SafeMessage().isEmpty());
    fixture.bridge.AnswerLogin(CrunchyrollError::None, LoginFor());

    QCOMPARE(fixture.account->State(), PluginAccountState::Connected);
    QCOMPARE(fixture.account->DisplayName(), QStringLiteral("Ana"));
    QCOMPARE(fixture.connected, 1);
    QCOMPARE(changes, 2);
    QCOMPARE(fixture.secrets.values.keys(), QStringList{StoredKey});
    QCOMPARE(QJsonDocument::fromJson(fixture.Stored().toUtf8()).object(),
             QJsonObject({{"token", "private-token"}, {"deviceId", "private-device"},
                          {"profileId", "private-profile"}, {"profileName", "Ana"}}));
}

void CrunchyrollAccountTests::unfinishedLoginKeepsThePreviousSession_data() {
    QTest::addColumn<CrunchyrollError>("error");
    QTest::addColumn<bool>("explained");
    QTest::newRow("cancelled") << CrunchyrollError::LoginCancelled << false;
    QTest::newRow("network") << CrunchyrollError::Network << true;
    QTest::newRow("webview") << CrunchyrollError::WebViewUnavailable << true;
}

void CrunchyrollAccountTests::unfinishedLoginKeepsThePreviousSession() {
    QFETCH(CrunchyrollError, error);
    QFETCH(bool, explained);
    Fixture fixture;
    fixture.Login();
    const auto stored = fixture.Stored();

    fixture.account->ConnectAccount();
    fixture.bridge.AnswerLogin(error);

    QCOMPARE(fixture.account->State(), PluginAccountState::Connected);
    QCOMPARE(fixture.account->DisplayName(), QStringLiteral("Ana"));
    QCOMPARE(!fixture.account->SafeMessage().isEmpty(), explained);
    QCOMPARE(fixture.Stored(), stored);
    QCOMPARE(fixture.connected, 1);
}

void CrunchyrollAccountTests::unsavedLoginGoesBackToThePreviousSession() {
    Fixture fixture;
    fixture.Login();
    fixture.secrets.failing = true;

    fixture.Login(LoginFor("other-token", "other-profile", "Bia"));

    QCOMPARE(fixture.account->State(), PluginAccountState::Connected);
    QCOMPARE(fixture.account->DisplayName(), QStringLiteral("Ana"));
    QVERIFY(!fixture.account->SafeMessage().isEmpty());
    // The bridge already uses the new login: it ends, and the owner resumes the previous one.
    QCOMPARE(fixture.bridge.requests.last(), QStringLiteral("shutdown"));
    QCOMPARE(fixture.connected, 2);
}

void CrunchyrollAccountTests::secondConnectOpensNoSecondWindow() {
    Fixture fixture;
    fixture.account->ConnectAccount();
    fixture.account->ConnectAccount();

    QCOMPARE(fixture.bridge.requests, QStringList{"login"});
}

void CrunchyrollAccountTests::cancelClosesTheWindow() {
    Fixture fixture;
    fixture.account->CancelConnect();
    QVERIFY(fixture.bridge.requests.isEmpty());

    fixture.account->ConnectAccount();
    fixture.account->CancelConnect();
    fixture.bridge.AnswerLogin(CrunchyrollError::LoginCancelled);

    QCOMPARE(fixture.bridge.requests, QStringList({"login", "cancelLogin"}));
    QCOMPARE(fixture.account->State(), PluginAccountState::Disconnected);
}

void CrunchyrollAccountTests::disconnectDuringLoginIgnoresItsResult() {
    Fixture fixture;
    fixture.account->ConnectAccount();
    QString error;
    QVERIFY(fixture.account->DisconnectAccount(error));
    fixture.bridge.AnswerLogin(CrunchyrollError::None, LoginFor());

    QCOMPARE(fixture.account->State(), PluginAccountState::Disconnected);
    QVERIFY(fixture.secrets.values.isEmpty());
    QCOMPARE(fixture.connected, 0);

    fixture.Login();
    QCOMPARE(fixture.account->State(), PluginAccountState::Connected);
}

void CrunchyrollAccountTests::resumeUsesTheSavedSession() {
    Fixture fixture;
    fixture.Login();
    fixture.Open();
    QVERIFY(fixture.account->hasSavedSession());
    QCOMPARE(fixture.account->State(), PluginAccountState::Connected);
    QCOMPARE(fixture.account->DisplayName(), QStringLiteral("Ana"));

    fixture.Resume();
    QCOMPARE(fixture.bridge.resumedSession, LoginFor().session);
    fixture.bridge.AnswerResume(CrunchyrollError::None, LoginFor("private-token", "private-profile", "Ana Maria"));

    QCOMPARE(fixture.resumed, QList{CrunchyrollError::None});
    QCOMPARE(fixture.account->DisplayName(), QStringLiteral("Ana Maria"));
}

void CrunchyrollAccountTests::resumeWithoutSessionNeedsNoBridge() {
    Fixture fixture;
    fixture.Resume();

    QCOMPARE(fixture.resumed, QList{CrunchyrollError::NotAuthenticated});
    QVERIFY(fixture.bridge.requests.isEmpty());
}

void CrunchyrollAccountTests::resumeWithAnotherProfileNeedsLogin() {
    Fixture fixture;
    fixture.Login();
    const auto stored = fixture.Stored();
    fixture.Resume();
    fixture.bridge.AnswerResume(CrunchyrollError::None, LoginFor("private-token", "other-profile", "Bia"));

    QCOMPARE(fixture.resumed, QList{CrunchyrollError::NotAuthenticated});
    QCOMPARE(fixture.account->State(), PluginAccountState::NeedsLogin);
    QCOMPARE(fixture.Stored(), stored);
}

void CrunchyrollAccountTests::networkFailureKeepsTheSecret() {
    Fixture fixture;
    fixture.Login();
    const auto stored = fixture.Stored();
    fixture.Resume();
    fixture.bridge.AnswerResume(CrunchyrollError::Network);

    QCOMPARE(fixture.resumed, QList{CrunchyrollError::Network});
    QCOMPARE(fixture.Stored(), stored);
}

void CrunchyrollAccountTests::resumeIsIgnoredAfterAnotherLogin() {
    Fixture fixture;
    fixture.Login();
    fixture.Resume();
    fixture.Login(LoginFor("other-token", "other-profile", "Bia"));
    fixture.bridge.AnswerResume(CrunchyrollError::None, LoginFor());

    QVERIFY(fixture.resumed.isEmpty());
    QCOMPARE(fixture.account->State(), PluginAccountState::Connected);
    QCOMPARE(fixture.account->DisplayName(), QStringLiteral("Bia"));
    QVERIFY(fixture.Stored().contains("other-token"));
}

void CrunchyrollAccountTests::changedTokenIsStored() {
    Fixture fixture;
    fixture.Login();
    fixture.account->UpdateSession({.token = "renewed-token", .deviceId = "private-device"});

    QVERIFY(fixture.Stored().contains("renewed-token"));
    QVERIFY(fixture.Stored().contains("private-profile"));
    fixture.Resume();
    QCOMPARE(fixture.bridge.resumedSession.token, QStringLiteral("renewed-token"));
}

void CrunchyrollAccountTests::sameTokenIsNotRewritten() {
    Fixture fixture;
    fixture.Login();
    fixture.account->UpdateSession(LoginFor().session);
    fixture.Resume();
    fixture.bridge.AnswerResume(CrunchyrollError::None, LoginFor());

    QCOMPARE(fixture.secrets.writes, 1);
}

void CrunchyrollAccountTests::updateAfterDisconnectIsIgnored() {
    Fixture fixture;
    fixture.Login();
    QString error;
    QVERIFY(fixture.account->DisconnectAccount(error));
    fixture.account->UpdateSession({.token = "renewed-token", .deviceId = "private-device"});

    QVERIFY(fixture.secrets.values.isEmpty());
}

void CrunchyrollAccountTests::disconnectClearsTheSecret() {
    Fixture fixture;
    fixture.Login();
    QString error;
    QVERIFY(fixture.account->DisconnectAccount(error));

    QVERIFY(fixture.secrets.values.isEmpty());
    QVERIFY(!fixture.account->hasSavedSession());
    QCOMPARE(fixture.account->State(), PluginAccountState::Disconnected);
    QCOMPARE(fixture.account->DisplayName(), QString());
    QCOMPARE(fixture.bridge.requests.last(), QStringLiteral("shutdown"));
    QCOMPARE(fixture.disconnected, 1);
}

void CrunchyrollAccountTests::failedDisconnectKeepsTheAccount() {
    Fixture fixture;
    fixture.Login();
    fixture.secrets.failing = true;
    QString error;
    QVERIFY(!fixture.account->DisconnectAccount(error));

    QCOMPARE(error, QStringLiteral("store-unavailable"));
    QCOMPARE(fixture.account->State(), PluginAccountState::Connected);
    QCOMPARE(fixture.disconnected, 0);
}

void CrunchyrollAccountTests::corruptedSecretNeedsLogin() {
    Fixture fixture;
    for (const auto &stored : {"not json", R"({"token":"private-token"})"}) {
        fixture.secrets.values.insert(StoredKey, stored);
        fixture.Open();
        QCOMPARE(fixture.account->State(), PluginAccountState::NeedsLogin);
        QVERIFY(!fixture.account->hasSavedSession());
        QCOMPARE(fixture.warnings.size(), 1);
        QVERIFY(!fixture.warnings.takeFirst().contains("private"));
    }
}

void CrunchyrollAccountTests::storeFailuresAreLoggedWithoutSecrets() {
    Fixture fixture;
    fixture.Login();
    fixture.secrets.failing = true;

    fixture.Open();
    QCOMPARE(fixture.account->State(), PluginAccountState::NeedsLogin);
    QCOMPARE(fixture.warnings.size(), 1);
    fixture.Login();
    QCOMPARE(fixture.warnings.size(), 2);
    for (const auto &warning : fixture.warnings) {
        QVERIFY(warning.contains("store-unavailable"));
        QVERIFY(!warning.contains("private"));
    }
}

void CrunchyrollAccountTests::unsavedResumeKeepsTheNewToken() {
    Fixture fixture;
    fixture.Login();
    fixture.Resume();
    fixture.secrets.failing = true;
    fixture.bridge.AnswerResume(CrunchyrollError::None, LoginFor("renewed-token"));

    QCOMPARE(fixture.resumed, QList{CrunchyrollError::None});
    QCOMPARE(fixture.warnings.size(), 1);
    fixture.Resume();
    QCOMPARE(fixture.bridge.resumedSession.token, QStringLiteral("renewed-token"));
}

void CrunchyrollAccountTests::marksChangeTheVisibleState() {
    Fixture fixture;
    fixture.Login();
    fixture.account->MarkUnavailable("Reason");
    QCOMPARE(fixture.account->State(), PluginAccountState::Unavailable);
    QCOMPARE(fixture.account->SafeMessage(), QStringLiteral("Reason"));
    fixture.account->MarkConnected();
    QCOMPARE(fixture.account->State(), PluginAccountState::Connected);
    QVERIFY(fixture.account->SafeMessage().isEmpty());
    fixture.account->MarkNeedsLogin();
    QCOMPARE(fixture.account->State(), PluginAccountState::NeedsLogin);
    QVERIFY(fixture.account->hasSavedSession());

    // A login in progress stays visible whatever happens to the previous one.
    fixture.account->ConnectAccount();
    fixture.account->MarkUnavailable("Reason");
    QCOMPARE(fixture.account->State(), PluginAccountState::Connecting);
}

void CrunchyrollAccountTests::messagesNeverContainSecrets() {
    for (int value = 0; value <= static_cast<int>(CrunchyrollError::BridgeCrashed); ++value) {
        const auto error = static_cast<CrunchyrollError>(value);
        Fixture fixture;
        fixture.account->ConnectAccount();
        fixture.bridge.AnswerLogin(error, LoginFor());
        const auto message = fixture.account->SafeMessage();
        const bool silent = error == CrunchyrollError::None || error == CrunchyrollError::LoginCancelled;
        QCOMPARE(message.isEmpty(), silent);
        QVERIFY(!message.contains("private"));
    }
}

QTEST_MAIN(CrunchyrollAccountTests)
#include "CrunchyrollAccountTests.moc"
