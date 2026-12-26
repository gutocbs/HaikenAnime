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
        account = std::make_unique<CrunchyrollAccount>(bridge, secrets);
        account->SetSessionCallbacks([this] { ++connected; }, [this] { ++disconnected; });
    }
    void Login(const CrunchyrollLogin &login = LoginFor()) {
        account->connectAccount();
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
    void marksChangeTheVisibleState();
    void messagesNeverContainSecrets();
};

void CrunchyrollAccountTests::loginStoresOneSecretWithTheProfile() {
    Fixture fixture;
    int changes = 0;
    fixture.account->setChangedCallback([&] { ++changes; });
    QCOMPARE(fixture.account->state(), PluginAccountState::Disconnected);

    fixture.account->connectAccount();
    QCOMPARE(fixture.account->state(), PluginAccountState::Connecting);
    QVERIFY(!fixture.account->safeMessage().isEmpty());
    fixture.bridge.AnswerLogin(CrunchyrollError::None, LoginFor());

    QCOMPARE(fixture.account->state(), PluginAccountState::Connected);
    QCOMPARE(fixture.account->displayName(), QStringLiteral("Ana"));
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

    fixture.account->connectAccount();
    fixture.bridge.AnswerLogin(error);

    QCOMPARE(fixture.account->state(), PluginAccountState::Connected);
    QCOMPARE(fixture.account->displayName(), QStringLiteral("Ana"));
    QCOMPARE(!fixture.account->safeMessage().isEmpty(), explained);
    QCOMPARE(fixture.Stored(), stored);
    QCOMPARE(fixture.connected, 1);
}

void CrunchyrollAccountTests::unsavedLoginGoesBackToThePreviousSession() {
    Fixture fixture;
    fixture.Login();
    fixture.secrets.failing = true;

    fixture.Login(LoginFor("other-token", "other-profile", "Bia"));

    QCOMPARE(fixture.account->state(), PluginAccountState::Connected);
    QCOMPARE(fixture.account->displayName(), QStringLiteral("Ana"));
    QVERIFY(!fixture.account->safeMessage().isEmpty());
    // The bridge already uses the new login: it ends, and the owner resumes the previous one.
    QCOMPARE(fixture.bridge.requests.last(), QStringLiteral("shutdown"));
    QCOMPARE(fixture.connected, 2);
}

void CrunchyrollAccountTests::secondConnectOpensNoSecondWindow() {
    Fixture fixture;
    fixture.account->connectAccount();
    fixture.account->connectAccount();

    QCOMPARE(fixture.bridge.requests, QStringList{"login"});
}

void CrunchyrollAccountTests::cancelClosesTheWindow() {
    Fixture fixture;
    fixture.account->cancelConnect();
    QVERIFY(fixture.bridge.requests.isEmpty());

    fixture.account->connectAccount();
    fixture.account->cancelConnect();
    fixture.bridge.AnswerLogin(CrunchyrollError::LoginCancelled);

    QCOMPARE(fixture.bridge.requests, QStringList({"login", "cancelLogin"}));
    QCOMPARE(fixture.account->state(), PluginAccountState::Disconnected);
}

void CrunchyrollAccountTests::disconnectDuringLoginIgnoresItsResult() {
    Fixture fixture;
    fixture.account->connectAccount();
    QString error;
    QVERIFY(fixture.account->disconnectAccount(error));
    fixture.bridge.AnswerLogin(CrunchyrollError::None, LoginFor());

    QCOMPARE(fixture.account->state(), PluginAccountState::Disconnected);
    QVERIFY(fixture.secrets.values.isEmpty());
    QCOMPARE(fixture.connected, 0);

    fixture.Login();
    QCOMPARE(fixture.account->state(), PluginAccountState::Connected);
}

void CrunchyrollAccountTests::resumeUsesTheSavedSession() {
    Fixture fixture;
    fixture.Login();
    fixture.Open();
    QVERIFY(fixture.account->hasSavedSession());
    QCOMPARE(fixture.account->state(), PluginAccountState::Connected);
    QCOMPARE(fixture.account->displayName(), QStringLiteral("Ana"));

    fixture.Resume();
    QCOMPARE(fixture.bridge.resumedSession, LoginFor().session);
    fixture.bridge.AnswerResume(CrunchyrollError::None, LoginFor("private-token", "private-profile", "Ana Maria"));

    QCOMPARE(fixture.resumed, QList{CrunchyrollError::None});
    QCOMPARE(fixture.account->displayName(), QStringLiteral("Ana Maria"));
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
    QCOMPARE(fixture.account->state(), PluginAccountState::NeedsLogin);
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
    QCOMPARE(fixture.account->state(), PluginAccountState::Connected);
    QCOMPARE(fixture.account->displayName(), QStringLiteral("Bia"));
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
    QVERIFY(fixture.account->disconnectAccount(error));
    fixture.account->UpdateSession({.token = "renewed-token", .deviceId = "private-device"});

    QVERIFY(fixture.secrets.values.isEmpty());
}

void CrunchyrollAccountTests::disconnectClearsTheSecret() {
    Fixture fixture;
    fixture.Login();
    QString error;
    QVERIFY(fixture.account->disconnectAccount(error));

    QVERIFY(fixture.secrets.values.isEmpty());
    QVERIFY(!fixture.account->hasSavedSession());
    QCOMPARE(fixture.account->state(), PluginAccountState::Disconnected);
    QCOMPARE(fixture.account->displayName(), QString());
    QCOMPARE(fixture.bridge.requests.last(), QStringLiteral("shutdown"));
    QCOMPARE(fixture.disconnected, 1);
}

void CrunchyrollAccountTests::failedDisconnectKeepsTheAccount() {
    Fixture fixture;
    fixture.Login();
    fixture.secrets.failing = true;
    QString error;
    QVERIFY(!fixture.account->disconnectAccount(error));

    QCOMPARE(error, QStringLiteral("store-unavailable"));
    QCOMPARE(fixture.account->state(), PluginAccountState::Connected);
    QCOMPARE(fixture.disconnected, 0);
}

void CrunchyrollAccountTests::corruptedSecretNeedsLogin() {
    Fixture fixture;
    for (const auto &stored : {"not json", R"({"token":"private-token"})"}) {
        fixture.secrets.values.insert(StoredKey, stored);
        fixture.Open();
        QCOMPARE(fixture.account->state(), PluginAccountState::NeedsLogin);
        QVERIFY(!fixture.account->hasSavedSession());
    }
}

void CrunchyrollAccountTests::marksChangeTheVisibleState() {
    Fixture fixture;
    fixture.Login();
    fixture.account->MarkUnavailable("Reason");
    QCOMPARE(fixture.account->state(), PluginAccountState::Unavailable);
    QCOMPARE(fixture.account->safeMessage(), QStringLiteral("Reason"));
    fixture.account->MarkConnected();
    QCOMPARE(fixture.account->state(), PluginAccountState::Connected);
    QVERIFY(fixture.account->safeMessage().isEmpty());
    fixture.account->MarkNeedsLogin();
    QCOMPARE(fixture.account->state(), PluginAccountState::NeedsLogin);
    QVERIFY(fixture.account->hasSavedSession());

    // A login in progress stays visible whatever happens to the previous one.
    fixture.account->connectAccount();
    fixture.account->MarkUnavailable("Reason");
    QCOMPARE(fixture.account->state(), PluginAccountState::Connecting);
}

void CrunchyrollAccountTests::messagesNeverContainSecrets() {
    for (int value = 0; value <= static_cast<int>(CrunchyrollError::BridgeCrashed); ++value) {
        const auto error = static_cast<CrunchyrollError>(value);
        Fixture fixture;
        fixture.account->connectAccount();
        fixture.bridge.AnswerLogin(error, LoginFor());
        const auto message = fixture.account->safeMessage();
        const bool silent = error == CrunchyrollError::None || error == CrunchyrollError::LoginCancelled;
        QCOMPARE(message.isEmpty(), silent);
        QVERIFY(!message.contains("private"));
    }
}

QTEST_MAIN(CrunchyrollAccountTests)
#include "CrunchyrollAccountTests.moc"
