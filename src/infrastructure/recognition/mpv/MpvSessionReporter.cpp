#include "MpvSessionReporter.h"

#include <QDir>

#include <utility>

bool IsSameMpvFile(const QString &left, const QString &right) {
    return QDir::cleanPath(QDir::fromNativeSeparators(left))
               .compare(QDir::cleanPath(QDir::fromNativeSeparators(right)), Qt::CaseInsensitive) == 0;
}

StopReason StopReasonForMpvEndFile(const QString &reason) {
    if (reason == QStringLiteral("eof")) return StopReason::Ended;
    if (reason == QStringLiteral("error")) return StopReason::Unavailable;
    if (reason == QStringLiteral("redirect")) return StopReason::Replaced;
    return StopReason::Closed;
}

MpvSessionReporter::MpvSessionReporter(Dependencies dependencies, PlaybackSession session, EpisodeCandidate candidate)
    : dependencies_(std::move(dependencies)), session_(std::move(session)), candidate_(std::move(candidate)) {}

void MpvSessionReporter::Start() {
    if (started_ || finished_) return;
    started_ = true;
    // Time only counts once playback can be observed, not while mpv was still opening its IPC pipe.
    session_.startedAt = dependencies_.clock();
    if (auto *observer = dependencies_.observer()) observer->onSessionStarted(session_, candidate_);
}

void MpvSessionReporter::OnProperty(const QString &name, const QJsonValue &data) {
    if (!started_ || finished_) return;
    const auto observedAt = dependencies_.clock();
    if (name == QStringLiteral("media-title") || name == QStringLiteral("duration")) {
        OnDetail(name, data);
        return;
    }
    if (name == QStringLiteral("pause")) {
        if (!data.isBool()) return;
        state_ = data.toBool() ? PlaybackState::Paused : PlaybackState::Playing;
    } else if (name == QStringLiteral("time-pos")) {
        if (!data.isDouble()) return;
        position_ = std::chrono::seconds(static_cast<qint64>(data.toDouble()));
        // time-pos changes many times per second; one report per second is enough for the policy.
        if (lastPositionReportAt_.isValid() && lastPositionReportAt_.secsTo(observedAt) < 1) return;
        lastPositionReportAt_ = observedAt;
    } else {
        return;
    }
    if (auto *observer = dependencies_.observer()) {
        observer->onSessionUpdated(session_.id,
                                   {.position = position_, .state = state_, .available = true, .observedAt = observedAt});
    }
}

void MpvSessionReporter::OnDetail(const QString &name, const QJsonValue &data) {
    auto details = session_.details;
    if (name == QStringLiteral("media-title") && data.isString()) details.title = data.toString();
    if (name == QStringLiteral("duration") && data.isDouble()) {
        details.durationSeconds = static_cast<int>(data.toDouble());
    }
    if (details == session_.details) return;
    if (!session_.details.durationSeconds && details.durationSeconds && dependencies_.info) {
        dependencies_.info(
            QStringLiteral("mpv session: %1 duration=%2s").arg(session_.id.key()).arg(*details.durationSeconds));
    }
    session_.details = details;
    if (auto *observer = dependencies_.observer()) observer->onSessionDetailsChanged(session_.id, details);
}

void MpvSessionReporter::Finish(const StopReason reason) {
    if (finished_) return;
    finished_ = true;
    if (!started_) return;
    if (!session_.details.durationSeconds && dependencies_.info) {
        dependencies_.info(QStringLiteral("mpv session: %1 duration=unknown").arg(session_.id.key()));
    }
    if (auto *observer = dependencies_.observer()) observer->onSessionStopped(session_.id, reason);
}
