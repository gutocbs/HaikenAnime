#include <QtTest>

#include <QLockFile>

#include "../../src/infrastructure/recognition/crunchyroll/CrunchyrollBridgeClient.h"

namespace {
const CrunchyrollSession Session{.token = QStringLiteral("private-token"), .deviceId = QStringLiteral("private-device")};

struct Fixture {
    explicit Fixture(const QStringList &arguments, const int timeoutMs = 5000)
        : client({.executable = QStringLiteral(FAKE_BRIDGE_PATH),
                  .arguments = arguments,
                  .requestTimeoutMs = timeoutMs,
                  .shutdownTimeoutMs = 200},
                 [this](const QString &line) { log.append(line); }) {}

    void RequestHistory() {
        client.history([this](const CrunchyrollError error, const CrunchyrollHistory &value) {
            errors.append(error);
            history = value;
        });
    }
    void Resume() {
        client.resume(Session, [this](const CrunchyrollError error, const CrunchyrollLogin &value) {
            errors.append(error);
            login = value;
        });
    }

    QStringList log;
    QList<CrunchyrollError> errors;
    CrunchyrollHistory history;
    CrunchyrollLogin login;
    CrunchyrollBridgeClient client;
};
}

class CrunchyrollBridgeClientTests final : public QObject {
    Q_OBJECT

private slots:
    void historyIsParsed();
    void resumeReturnsTheProfile();
    void splitLineKeepsUnicodeTitles();
    void errorCodesAreMapped_data();
    void errorCodesAreMapped();
    void unusableAnswerIsInvalidResponse_data();
    void unusableAnswerIsInvalidResponse();
    void timeoutIsNetworkError();
    void loginHasNoTimeout();
    void crashFailsPendingRequestsOnceAndNextRequestRestarts();
    void missingExecutableIsBridgeMissing();
    void otherProtocolIsBridgeIncompatible();
    void shutdownDropsPendingRequests();
    void shutdownKillsAStuckProcess();
    void noCallbackAfterDestruction();
    void secretsStayOutOfLogArgumentsAndEnvironment();
};

void CrunchyrollBridgeClientTests::historyIsParsed() {
    Fixture fixture({"ok"});
    QVERIFY(fixture.client.isAvailable());
    fixture.RequestHistory();
    QVERIFY(fixture.errors.isEmpty());

    QTRY_COMPARE(fixture.errors, QList{CrunchyrollError::None});
    QCOMPARE(fixture.history.items.size(), 2);
    const auto &episode = fixture.history.items.first();
    QCOMPARE(episode.contentId, QStringLiteral("GEPISODE"));
    QCOMPARE(episode.kind, CrunchyrollKind::Episode);
    QCOMPARE(episode.seasonNumber, 1);
    QCOMPARE(episode.episodeNumber, 1);
    QCOMPARE(episode.durationSeconds, 1440);
    QCOMPARE(episode.sequenceNumber, 1.0);
    QCOMPARE(episode.playheadSeconds, 730);
    QCOMPARE(episode.datePlayed, QDateTime(QDate(2026, 12, 25), QTime(20, 0), QTimeZone::UTC));
    const auto &movie = fixture.history.items.last();
    QCOMPARE(movie.kind, CrunchyrollKind::Movie);
    QVERIFY(!movie.episodeNumber.has_value());
    QVERIFY(movie.fullyWatched);
    QCOMPARE(fixture.history.session->token, QStringLiteral("renewed-token"));
}

void CrunchyrollBridgeClientTests::resumeReturnsTheProfile() {
    Fixture fixture({"ok"});
    fixture.Resume();

    QTRY_COMPARE(fixture.errors, QList{CrunchyrollError::None});
    QCOMPARE(fixture.login.session, Session);
    QCOMPARE(fixture.login.profile.id, QStringLiteral("profile-1"));
    QCOMPARE(fixture.login.profile.name, QStringLiteral("Ana"));
}

void CrunchyrollBridgeClientTests::splitLineKeepsUnicodeTitles() {
    Fixture fixture({"split"});
    fixture.RequestHistory();

    QTRY_COMPARE(fixture.errors, QList{CrunchyrollError::None});
    QCOMPARE(fixture.history.items.first().seriesTitle, QString::fromUtf8("進撃の巨人"));
}

void CrunchyrollBridgeClientTests::errorCodesAreMapped_data() {
    QTest::addColumn<CrunchyrollError>("expected");
    QTest::newRow("login_cancelled") << CrunchyrollError::LoginCancelled;
    QTest::newRow("webview_unavailable") << CrunchyrollError::WebViewUnavailable;
    QTest::newRow("not_authenticated") << CrunchyrollError::NotAuthenticated;
    QTest::newRow("unauthorized") << CrunchyrollError::Unauthorized;
    QTest::newRow("network") << CrunchyrollError::Network;
    QTest::newRow("rate_limited") << CrunchyrollError::RateLimited;
    QTest::newRow("blocked") << CrunchyrollError::Blocked;
    QTest::newRow("invalid_response") << CrunchyrollError::InvalidResponse;
    QTest::newRow("internal") << CrunchyrollError::Internal;
    QTest::newRow("something_new") << CrunchyrollError::Internal;
}

void CrunchyrollBridgeClientTests::errorCodesAreMapped() {
    QFETCH(CrunchyrollError, expected);
    Fixture fixture({"error", QString::fromLatin1(QTest::currentDataTag())});
    fixture.RequestHistory();

    QTRY_COMPARE(fixture.errors, QList{expected});
}

void CrunchyrollBridgeClientTests::unusableAnswerIsInvalidResponse_data() {
    QTest::addColumn<QString>("mode");
    QTest::newRow("not json") << "garbage";
    QTest::newRow("item without required fields") << "incomplete";
}

void CrunchyrollBridgeClientTests::unusableAnswerIsInvalidResponse() {
    QFETCH(QString, mode);
    Fixture fixture({mode});
    fixture.RequestHistory();

    QTRY_COMPARE(fixture.errors, QList{CrunchyrollError::InvalidResponse});
    QVERIFY(fixture.history.items.isEmpty());
}

void CrunchyrollBridgeClientTests::timeoutIsNetworkError() {
    Fixture fixture({"silent"}, 1000);
    fixture.Resume();
    QTRY_COMPARE(fixture.errors, QList{CrunchyrollError::None});
    fixture.RequestHistory();

    QTRY_COMPARE(fixture.errors, QList({CrunchyrollError::None, CrunchyrollError::Network}));
}

void CrunchyrollBridgeClientTests::loginHasNoTimeout() {
    Fixture fixture({"silent"}, 200);
    // Starting the process may take longer than this short limit on a busy machine.
    QList<CrunchyrollError> logins;
    fixture.client.login([&](const CrunchyrollError error, const CrunchyrollLogin &) { logins.append(error); });

    QTRY_COMPARE(logins, QList{CrunchyrollError::None});
}

void CrunchyrollBridgeClientTests::crashFailsPendingRequestsOnceAndNextRequestRestarts() {
    Fixture fixture({"crash"});
    fixture.RequestHistory();
    fixture.RequestHistory();

    QTRY_COMPARE(fixture.errors, QList({CrunchyrollError::BridgeCrashed, CrunchyrollError::BridgeCrashed}));
    QVERIFY(!fixture.log.join('\n').contains("private detail"));

    fixture.errors.clear();
    fixture.Resume();
    QTRY_COMPARE(fixture.errors, QList{CrunchyrollError::None});
}

void CrunchyrollBridgeClientTests::missingExecutableIsBridgeMissing() {
    CrunchyrollBridgeClient client({.executable = QStringLiteral("missing/crunchyroll-bridge.exe")});
    QVERIFY(!client.isAvailable());
    QList<CrunchyrollError> errors;
    client.history([&](const CrunchyrollError error, const CrunchyrollHistory &) { errors.append(error); });
    QVERIFY(errors.isEmpty());

    QTRY_COMPARE(errors, QList{CrunchyrollError::BridgeMissing});
}

void CrunchyrollBridgeClientTests::otherProtocolIsBridgeIncompatible() {
    Fixture fixture({"old-protocol"});
    fixture.RequestHistory();

    QTRY_COMPARE(fixture.errors, QList{CrunchyrollError::BridgeIncompatible});
}

void CrunchyrollBridgeClientTests::shutdownDropsPendingRequests() {
    Fixture fixture({"ok"});
    fixture.RequestHistory();
    fixture.client.shutdown();
    fixture.Resume();

    QTRY_COMPARE(fixture.errors.size(), 1);
    QTest::qWait(50);
    QCOMPARE(fixture.errors, QList{CrunchyrollError::None});
    QCOMPARE(fixture.login.profile.name, QStringLiteral("Ana"));
    QVERIFY(fixture.history.items.isEmpty());
}

void CrunchyrollBridgeClientTests::shutdownKillsAStuckProcess() {
    QTemporaryDir directory;
    const auto lockPath = directory.filePath("alive.lock");
    Fixture fixture({"ignore-exit", lockPath});
    fixture.Resume();
    QTRY_COMPARE(fixture.errors.size(), 1);
    // A lock left by a process that no longer exists counts as free.
    QVERIFY(!QLockFile(lockPath).tryLock());

    fixture.client.shutdown();

    QTRY_VERIFY(QLockFile(lockPath).tryLock());
}

void CrunchyrollBridgeClientTests::noCallbackAfterDestruction() {
    int calls = 0;
    {
        CrunchyrollBridgeClient client({.executable = QStringLiteral(FAKE_BRIDGE_PATH), .arguments = {"ok"}});
        client.history([&](CrunchyrollError, const CrunchyrollHistory &) { ++calls; });
    }
    {
        CrunchyrollBridgeClient client({.executable = QStringLiteral("missing.exe")});
        client.history([&](CrunchyrollError, const CrunchyrollHistory &) { ++calls; });
    }
    QTest::qWait(200);

    QCOMPARE(calls, 0);
}

void CrunchyrollBridgeClientTests::secretsStayOutOfLogArgumentsAndEnvironment() {
    Fixture fixture({"crash"});
    fixture.Resume();
    QTRY_COMPARE(fixture.errors.size(), 1);
    QCOMPARE(fixture.login.profile.name, QStringLiteral("Ana"));
    fixture.RequestHistory();
    QTRY_COMPARE(fixture.errors.size(), 2);

    const auto log = fixture.log.join('\n');
    QVERIFY(!log.isEmpty());
    for (const auto &secret : {"private-token", "private-device", "profile-1", "Ana"}) QVERIFY(!log.contains(secret));
}

QTEST_MAIN(CrunchyrollBridgeClientTests)
#include "CrunchyrollBridgeClientTests.moc"
