#ifndef HAIKENANIME_CRUNCHYROLLBRIDGECLIENT_H
#define HAIKENANIME_CRUNCHYROLLBRIDGECLIENT_H

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <functional>

#include "ICrunchyrollBridge.h"

class QProcess;

struct CrunchyrollBridgeOptions final {
    QString executable;
    QStringList arguments;
    int requestTimeoutMs = 30000;
    int shutdownTimeoutMs = 2000;
};

/// Runs crunchyroll-bridge and exchanges one JSON message per line with it. The process starts with
/// the first request and again after it ends.
class CrunchyrollBridgeClient final : public ICrunchyrollBridge {
public:
    static constexpr int ProtocolVersion = 1;

    /// Log lines never contain message contents.
    explicit CrunchyrollBridgeClient(CrunchyrollBridgeOptions options, std::function<void(const QString &)> log = {});
    ~CrunchyrollBridgeClient() override;

    [[nodiscard]] bool isAvailable() const override;
    void login(LoginCallback completion) override;
    void cancelLogin() override;
    void resume(const CrunchyrollSession &session, LoginCallback completion) override;
    void history(HistoryCallback completion) override;
    void shutdown() override;

private:
    using Handler = std::function<void(CrunchyrollError, const QJsonObject &)>;

    /// timeoutMs 0 waits without a limit.
    void Request(const QString &method, const QJsonObject &params, int timeoutMs, Handler handler);
    [[nodiscard]] qint64 AddPending(int timeoutMs, Handler handler);
    void Complete(qint64 id, CrunchyrollError error, const QJsonObject &result = {});
    void FailAll(CrunchyrollError error);
    void StartProcess();
    void OnHello(CrunchyrollError error, const QJsonObject &result);
    void ReadLines();
    void HandleLine(const QByteArray &line);
    void OnProcessEnded(const QString &reason);
    /// Asks the process to end, and kills it later if it does not.
    void EndProcess();
    void ForgetProcess();
    void Log(const QString &message) const;

    CrunchyrollBridgeOptions options_;
    std::function<void(const QString &)> log_;
    /// Keeps the login window's browser data out of the user's profile; removed with the client.
    QTemporaryDir browserData_;
    /// Owns every process, including processes that are still ending.
    QObject context_;
    QProcess *process_ = nullptr;
    QByteArray buffer_;
    qint64 errorBytes_ = 0;
    /// Messages waiting for the answer to "hello".
    QList<QByteArray> queued_;
    bool ready_ = false;
    qint64 nextId_ = 1;
    QMap<qint64, Handler> pending_;
};

#endif // HAIKENANIME_CRUNCHYROLLBRIDGECLIENT_H
