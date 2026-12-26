#include "CrunchyrollBridgeClient.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>

#include <utility>

namespace {
CrunchyrollError ErrorOf(const QString &code) {
    static const QHash<QString, CrunchyrollError> errors{
        {QStringLiteral("login_cancelled"), CrunchyrollError::LoginCancelled},
        {QStringLiteral("webview_unavailable"), CrunchyrollError::WebViewUnavailable},
        {QStringLiteral("not_authenticated"), CrunchyrollError::NotAuthenticated},
        {QStringLiteral("unauthorized"), CrunchyrollError::Unauthorized},
        {QStringLiteral("network"), CrunchyrollError::Network},
        {QStringLiteral("rate_limited"), CrunchyrollError::RateLimited},
        {QStringLiteral("blocked"), CrunchyrollError::Blocked},
        {QStringLiteral("invalid_response"), CrunchyrollError::InvalidResponse},
    };
    return errors.value(code, CrunchyrollError::Internal);
}

CrunchyrollKind KindOf(const QString &kind) {
    if (kind == QStringLiteral("episode")) return CrunchyrollKind::Episode;
    return kind == QStringLiteral("movie") ? CrunchyrollKind::Movie : CrunchyrollKind::Unknown;
}

std::optional<int> IntegerOf(const QJsonValue &value) {
    return value.isDouble() ? std::optional(value.toInt()) : std::nullopt;
}

std::optional<CrunchyrollSession> SessionOf(const QJsonValue &value) {
    CrunchyrollSession session{.token = value[QStringLiteral("token")].toString(),
                               .deviceId = value[QStringLiteral("deviceId")].toString()};
    if (session.token.isEmpty() || session.deviceId.isEmpty()) return std::nullopt;
    return session;
}

std::optional<CrunchyrollLogin> LoginOf(const QJsonObject &result) {
    const auto session = SessionOf(result[QStringLiteral("session")]);
    const auto profile = result[QStringLiteral("profile")];
    const auto id = profile[QStringLiteral("id")].toString();
    if (!session || id.isEmpty()) return std::nullopt;
    return CrunchyrollLogin{.session = *session,
                            .profile = {.id = id, .name = profile[QStringLiteral("name")].toString()}};
}

std::optional<CrunchyrollHistoryItem> ItemOf(const QJsonValue &value) {
    const auto text = [&](const char *key) { return value[QLatin1StringView(key)].toString(); };
    const auto playhead = IntegerOf(value[QStringLiteral("playheadSeconds")]);
    CrunchyrollHistoryItem item{.contentId = text("contentId"),
                                .kind = KindOf(text("kind")),
                                .seriesTitle = text("seriesTitle"),
                                .seasonTitle = text("seasonTitle"),
                                .title = text("title"),
                                .displayNumber = text("displayNumber"),
                                .seasonNumber = IntegerOf(value[QStringLiteral("seasonNumber")]),
                                .episodeNumber = IntegerOf(value[QStringLiteral("episodeNumber")]),
                                .durationSeconds = IntegerOf(value[QStringLiteral("durationSeconds")]),
                                .playheadSeconds = playhead.value_or(0),
                                .fullyWatched = value[QStringLiteral("fullyWatched")].toBool(),
                                .datePlayed = QDateTime::fromString(text("datePlayed"), Qt::ISODateWithMs)};
    if (const auto sequence = value[QStringLiteral("sequenceNumber")]; sequence.isDouble()) {
        item.sequenceNumber = sequence.toDouble();
    }
    if (item.contentId.isEmpty() || !playhead || !item.datePlayed.isValid()) return std::nullopt;
    return item;
}

std::optional<CrunchyrollHistory> HistoryOf(const QJsonObject &result) {
    const auto values = result[QStringLiteral("items")];
    if (!values.isArray()) return std::nullopt;
    CrunchyrollHistory history{.items = {}, .session = SessionOf(result[QStringLiteral("session")])};
    for (const auto &value : values.toArray()) {
        const auto item = ItemOf(value);
        if (!item) return std::nullopt;
        history.items.append(*item);
    }
    return history;
}

QByteArray MessageOf(const qint64 id, const QString &method, const QJsonObject &params) {
    QJsonObject message{{QStringLiteral("id"), id}, {QStringLiteral("method"), method}};
    if (!params.isEmpty()) message.insert(QStringLiteral("params"), params);
    return QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
}

/// Calls completion with the converted result, or with InvalidResponse when it cannot be converted.
template <typename Value, typename Convert>
auto Converting(std::function<void(CrunchyrollError, const Value &)> completion, Convert convert) {
    return [completion = std::move(completion), convert](const CrunchyrollError error, const QJsonObject &result) {
        if (error != CrunchyrollError::None) {
            completion(error, {});
        } else if (const auto value = convert(result)) {
            completion(CrunchyrollError::None, *value);
        } else {
            completion(CrunchyrollError::InvalidResponse, {});
        }
    };
}
}

CrunchyrollBridgeClient::CrunchyrollBridgeClient(CrunchyrollBridgeOptions options,
                                                 std::function<void(const QString &)> log)
    : options_(std::move(options)), log_(std::move(log)) {}

CrunchyrollBridgeClient::~CrunchyrollBridgeClient() {
    shutdown();
    for (auto *process : context_.findChildren<QProcess *>()) {
        if (process->state() == QProcess::NotRunning || process->waitForFinished(options_.shutdownTimeoutMs)) continue;
        process->kill();
        process->waitForFinished(options_.shutdownTimeoutMs);
    }
}

bool CrunchyrollBridgeClient::isAvailable() const {
    return QFileInfo(options_.executable).isFile();
}

void CrunchyrollBridgeClient::login(LoginCallback completion) {
    Request(QStringLiteral("login"), {}, 0, Converting<CrunchyrollLogin>(std::move(completion), LoginOf));
}

void CrunchyrollBridgeClient::cancelLogin() {
    if (process_ == nullptr) return;
    // Nothing waits for this answer: the pending login reports the result.
    Request(QStringLiteral("cancelLogin"), {}, 0, [](CrunchyrollError, const QJsonObject &) {});
}

void CrunchyrollBridgeClient::resume(const CrunchyrollSession &session, LoginCallback completion) {
    const QJsonObject params{{QStringLiteral("session"), QJsonObject{{QStringLiteral("token"), session.token},
                                                                     {QStringLiteral("deviceId"), session.deviceId}}}};
    Request(QStringLiteral("resume"), params, options_.requestTimeoutMs,
            Converting<CrunchyrollLogin>(std::move(completion), LoginOf));
}

void CrunchyrollBridgeClient::history(HistoryCallback completion) {
    Request(QStringLiteral("history"), {}, options_.requestTimeoutMs,
            Converting<CrunchyrollHistory>(std::move(completion), HistoryOf));
}

void CrunchyrollBridgeClient::shutdown() {
    pending_.clear();
    EndProcess();
}

void CrunchyrollBridgeClient::Request(const QString &method, const QJsonObject &params, const int timeoutMs,
                                      Handler handler) {
    if (process_ == nullptr && isAvailable()) StartProcess();
    const auto id = AddPending(process_ == nullptr ? 0 : timeoutMs, std::move(handler));
    if (process_ == nullptr) {
        QTimer::singleShot(0, &context_, [this, id] { Complete(id, CrunchyrollError::BridgeMissing); });
        return;
    }
    const auto message = MessageOf(id, method, params);
    if (ready_) {
        process_->write(message);
    } else {
        queued_.append(message);
    }
}

qint64 CrunchyrollBridgeClient::AddPending(const int timeoutMs, Handler handler) {
    const auto id = nextId_++;
    pending_.insert(id, std::move(handler));
    if (timeoutMs > 0) {
        QTimer::singleShot(timeoutMs, &context_, [this, id] { Complete(id, CrunchyrollError::Network); });
    }
    return id;
}

void CrunchyrollBridgeClient::Complete(const qint64 id, const CrunchyrollError error, const QJsonObject &result) {
    // Unknown ids are answers to requests that already timed out.
    if (const auto handler = pending_.take(id)) handler(error, result);
}

void CrunchyrollBridgeClient::FailAll(const CrunchyrollError error) {
    // Handlers may send new requests, which must not fail with the old ones.
    for (const auto &handler : std::exchange(pending_, {})) handler(error, {});
}

void CrunchyrollBridgeClient::StartProcess() {
    auto *process = new QProcess(&context_);
    process_ = process;
    ready_ = false;
    errorBytes_ = 0;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("WEBVIEW2_USER_DATA_FOLDER"), QDir::toNativeSeparators(browserData_.path()));
    process->setProcessEnvironment(environment);
    QObject::connect(process, &QProcess::readyReadStandardOutput, &context_, [this, process] {
        if (process == process_) ReadLines();
    });
    QObject::connect(process, &QProcess::readyReadStandardError, &context_, [this, process] {
        errorBytes_ += process->readAllStandardError().size();
    });
    QObject::connect(process, &QProcess::finished, &context_, [this, process](const int exitCode) {
        process->deleteLater();
        if (process != process_) return;
        ReadLines();
        if (process == process_) OnProcessEnded(QStringLiteral("exit=%1").arg(exitCode));
    });
    // Queued because a failure to start may be reported inside start(), before the request is pending.
    QObject::connect(process, &QProcess::errorOccurred, &context_, [this, process](const QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        process->deleteLater();
        if (process == process_) OnProcessEnded(QStringLiteral("failed-to-start"));
    }, Qt::QueuedConnection);
    process->start(options_.executable, options_.arguments);

    const auto id = AddPending(options_.requestTimeoutMs, [this](const CrunchyrollError error, const QJsonObject &result) {
        OnHello(error, result);
    });
    process->write(MessageOf(id, QStringLiteral("hello"), {}));
}

void CrunchyrollBridgeClient::OnHello(const CrunchyrollError error, const QJsonObject &result) {
    // A process that ended already failed every request.
    if (process_ == nullptr) return;
    if (error == CrunchyrollError::None && result[QStringLiteral("protocol")].toInt() == ProtocolVersion) {
        ready_ = true;
        for (const auto &message : std::exchange(queued_, {})) process_->write(message);
        return;
    }
    Log(QStringLiteral("Crunchyroll bridge refused: %1")
            .arg(error == CrunchyrollError::Network ? QStringLiteral("no answer") : QStringLiteral("other protocol")));
    EndProcess();
    FailAll(error == CrunchyrollError::Network ? CrunchyrollError::BridgeCrashed : CrunchyrollError::BridgeIncompatible);
}

void CrunchyrollBridgeClient::ReadLines() {
    buffer_ += process_->readAllStandardOutput();
    // Complete lines only: a read may end in the middle of a character.
    for (auto end = buffer_.indexOf('\n'); end >= 0; end = buffer_.indexOf('\n')) {
        const auto line = buffer_.first(end);
        buffer_.remove(0, end + 1);
        HandleLine(line);
    }
}

void CrunchyrollBridgeClient::HandleLine(const QByteArray &line) {
    const auto message = QJsonDocument::fromJson(line).object();
    const auto id = message[QStringLiteral("id")];
    const auto error = message[QStringLiteral("error")];
    const auto result = message[QStringLiteral("result")];
    if (!id.isDouble() || (!error.isObject() && !result.isObject())) {
        Log(QStringLiteral("Crunchyroll bridge sent an unreadable line: bytes=%1").arg(line.size()));
        FailAll(CrunchyrollError::InvalidResponse);
    } else if (error.isObject()) {
        Complete(id.toInteger(), ErrorOf(error[QStringLiteral("code")].toString()));
    } else {
        Complete(id.toInteger(), CrunchyrollError::None, result.toObject());
    }
}

void CrunchyrollBridgeClient::OnProcessEnded(const QString &reason) {
    Log(QStringLiteral("Crunchyroll bridge ended unexpectedly: %1 stderrBytes=%2").arg(reason).arg(errorBytes_));
    ForgetProcess();
    FailAll(CrunchyrollError::BridgeCrashed);
}

void CrunchyrollBridgeClient::EndProcess() {
    if (process_ == nullptr) return;
    auto *process = process_;
    process->write(MessageOf(nextId_++, QStringLiteral("shutdown"), {}));
    process->closeWriteChannel();
    QTimer::singleShot(options_.shutdownTimeoutMs, process, &QProcess::kill);
    ForgetProcess();
}

void CrunchyrollBridgeClient::ForgetProcess() {
    process_ = nullptr;
    ready_ = false;
    queued_.clear();
    buffer_.clear();
}

void CrunchyrollBridgeClient::Log(const QString &message) const {
    if (log_) log_(message);
}
