#include "CoverDownloadCoordinator.h"
#include "../infrastructure/logging/AsyncLogger.h"
#include <QFile>
#include <QTimer>

CoverDownloadCoordinator::CoverDownloadCoordinator(ICoverDownloader &downloader, ICoverCacheRepository &cache,
                                                   ICoverFileStore &files, CoverSettings settings, QObject *parent)
    : QObject(parent), downloader_(downloader), cache_(cache), files_(files), settings_(settings)
{
    if (!cache_.ReadAll(entries_, cacheReadError_) && cacheReadError_.isEmpty()) {
        cacheReadError_ = QStringLiteral("Unknown error.");
    }
}

void CoverDownloadCoordinator::setLogger(AsyncLogger *logger)
{
    logger_ = logger;
    if (logger_ && !cacheReadError_.isEmpty()) {
        logger_->warning(LogCategory::Covers, QStringLiteral("Could not read the cover cache: %1").arg(cacheReadError_));
        cacheReadError_.clear();
    }
}

QString CoverDownloadCoordinator::Key(const CoverRequest &r) const
{
    return QString::number(r.mediaId) + '|' + r.remoteUrl.toString() + '|' + CoverQualityName(r.quality);
}

void CoverDownloadCoordinator::Enqueue(const CoverRequest &input, const bool singleRequest)
{
    if (input.mediaId <= 0 || !input.remoteUrl.isValid()) return;
    CoverRequest request = input;
    request.generation = generation_;
    const QString key = Key(request);
    if (singleRequest) singleRequests_.insert(key);
    if (queued_.contains(key)) {
        return;
    }
    if (active_.contains(key)) return;
    const auto current = entries_.value(request.mediaId);
    if (current.mediaId == request.mediaId && current.remoteUrl == request.remoteUrl.toString()
        && current.quality == request.quality && files_.Exists(current.relativePath)) {
        if (singleRequest && logger_) {
            logger_->info(LogCategory::Covers,
                          QStringLiteral("Cached cover available for media %1.").arg(request.mediaId));
        }
        emit CoverAvailable(request.mediaId, files_.AbsolutePath(current.relativePath));
        emit CoverStateChanged(request.mediaId, CoverState::Available);
        singleRequests_.remove(key);
        return;
    }
    if (cooldowns_.value(key) > QDateTime::currentDateTimeUtc()) {
        singleRequests_.remove(key);
        return;
    }
    queued_.insert(key);
    (request.priority == CoverPriority::Visible ? visible_ : prefetch_).enqueue(request);
    emit CoverStateChanged(request.mediaId, CoverState::Queued);
}

void CoverDownloadCoordinator::RequestWindow(QList<CoverRequest> visible, QList<CoverRequest> prefetch)
{
    if (cleanupInProgress_) return;
    if (logger_) {
        logger_->info(LogCategory::Covers,
                      QStringLiteral("Cover window requested: %1 visible, %2 prefetch.")
                          .arg(visible.size()).arg(prefetch.size()));
    }
    QSet<QString> retained;
    for (auto &r : visible) { r.priority = CoverPriority::Visible; retained.insert(Key(r)); }
    for (auto &r : prefetch) { r.priority = CoverPriority::Prefetch; retained.insert(Key(r)); }
    auto prune = [&](QQueue<CoverRequest> &queue) {
        QQueue<CoverRequest> next;
        while (!queue.isEmpty()) {
            auto r = queue.dequeue();
            const auto key = Key(r);
            if (retained.contains(key) || singleRequests_.contains(key)) next.enqueue(r);
            else queued_.remove(key);
        }
        queue = next;
    };
    prune(visible_); prune(prefetch_);
    for (const auto &r : visible) Enqueue(r);
    for (const auto &r : prefetch) Enqueue(r);
    Pump();
}

void CoverDownloadCoordinator::RequestCover(CoverRequest request)
{
    if (cleanupInProgress_) return;
    request.priority = CoverPriority::Visible;
    Enqueue(request, true);
    Pump();
}

void CoverDownloadCoordinator::Pump()
{
    if (cleanupInProgress_) return;
    while (active_.size() < settings_.maxConcurrentDownloads && (!visible_.isEmpty() || !prefetch_.isEmpty())) {
        CoverRequest request = !visible_.isEmpty() ? visible_.dequeue() : prefetch_.dequeue();
        const QString key = Key(request);
        queued_.remove(key);
        emit CoverStateChanged(request.mediaId, CoverState::Downloading);
        const int attempt = attempts_.value(key, 0);
        if (logger_) {
            logger_->info(LogCategory::Covers,
                          QStringLiteral("Starting cover download for media %1 (attempt %2): %3")
                              .arg(request.mediaId).arg(attempt + 1).arg(request.remoteUrl.toString()));
        }
        quint64 id = downloader_.Start(request, [this, key, generation = generation_, attempt](CoverDownloadResult result) {
            Complete(key, generation, attempt, std::move(result));
        });
        active_.insert(key, {id, request});
    }
}

void CoverDownloadCoordinator::Complete(QString key, quint64 generation, int attempt, CoverDownloadResult result)
{
    const auto active = active_.constFind(key);
    if (active != active_.cend() && active->request.generation == generation) {
        active_.remove(key);
    }
    if (generation != generation_) {
        QFile::remove(result.temporaryPath);
        if (logger_) logger_->info(LogCategory::Covers, QStringLiteral("Discarded stale cover download for media %1.").arg(result.request.mediaId));
        Pump();
        return;
    }
    const bool temporary = result.failure == CoverFailureCategory::Transport || result.failure == CoverFailureCategory::HttpTemporary;
    if (!result.succeeded && temporary && attempt < settings_.maxRetries) {
        const int delay = qMax(settings_.retryDelayMs, result.retryAfterMs);
        attempts_[key] = attempt + 1;
        if (logger_) {
            logger_->warning(LogCategory::Covers,
                             QStringLiteral("Temporary cover download failure for media %1; retrying in %2 ms. HTTP %3: %4")
                                 .arg(result.request.mediaId).arg(delay).arg(result.httpStatus).arg(result.error));
        }
        QTimer::singleShot(delay, this, [this, key, request = result.request, generation] {
            if (generation != generation_ || active_.contains(key) || queued_.contains(key)) return;
            queued_.insert(key);
            (request.priority == CoverPriority::Visible ? visible_ : prefetch_).prepend(request);
            emit CoverStateChanged(request.mediaId, CoverState::Queued);
            Pump();
        });
        Pump();
        return;
    }
    if (!result.succeeded) {
        QFile::remove(result.temporaryPath);
        attempts_.remove(key);
        cooldowns_[key] = QDateTime::currentDateTimeUtc().addMSecs(settings_.failureCooldownMs);
        if (logger_) {
            logger_->error(LogCategory::Covers,
                           QStringLiteral("Cover download failed for media %1. HTTP %2: %3")
                               .arg(result.request.mediaId).arg(result.httpStatus).arg(result.error));
        }
        emit CoverStateChanged(result.request.mediaId, CoverState::Failed);
        singleRequests_.remove(key);
        Pump();
        return;
    }
    PublishedCover published;
    QString error;
    if (!files_.Publish(result.request.mediaId, result.request.remoteUrl.toString(), result.temporaryPath,
                        result.mimeType, published, error)) {
        QFile::remove(result.temporaryPath);
        if (logger_) logger_->error(LogCategory::Covers, QStringLiteral("Could not publish cover for media %1: %2").arg(result.request.mediaId).arg(error));
        emit CoverStateChanged(result.request.mediaId, CoverState::Failed);
        singleRequests_.remove(key);
        Pump();
        return;
    }
    CoverCacheEntry old = entries_.value(result.request.mediaId);
    CoverCacheEntry entry{result.request.mediaId, result.request.remoteUrl.toString(), result.request.quality,
                          published.relativePath, published.mimeType, published.byteSize, result.etag,
                          result.lastModified, QDateTime::currentDateTimeUtc()};
    if (!cache_.Upsert(entry, error)) {
        const QString persistenceError = error;
        QString cleanupError;
        files_.Remove(published.relativePath, cleanupError);
        QFile::remove(result.temporaryPath);
        if (logger_) logger_->error(LogCategory::Covers, QStringLiteral("Could not persist cover cache for media %1: %2").arg(result.request.mediaId).arg(persistenceError));
        emit CoverStateChanged(result.request.mediaId, CoverState::Failed);
        singleRequests_.remove(key);
        Pump();
        return;
    }
    entries_[entry.mediaId] = entry;
    singleRequests_.remove(key);
    attempts_.remove(key);
    if (old.mediaId && old.relativePath != entry.relativePath) files_.Remove(old.relativePath, error);
    QFile::remove(result.temporaryPath);
    if (logger_) logger_->info(LogCategory::Covers, QStringLiteral("Cover available for media %1: %2").arg(entry.mediaId).arg(files_.AbsolutePath(entry.relativePath)));
    emit CoverAvailable(entry.mediaId, files_.AbsolutePath(entry.relativePath));
    emit CoverStateChanged(entry.mediaId, CoverState::Available);
    Pump();
}

void CoverDownloadCoordinator::ReportMissingFile(int mediaId)
{
    QString error;
    entries_.remove(mediaId);
    if (!cache_.Remove(mediaId, error) && logger_) {
        logger_->warning(LogCategory::Covers,
                         QStringLiteral("Could not remove the cover cache entry of media %1: %2").arg(mediaId).arg(error));
    }
    emit CoverStateChanged(mediaId, CoverState::Missing);
}

CoverCacheCleanupResult CoverDownloadCoordinator::Clear()
{
    CoverCacheCleanupResult result;
    if (cleanupInProgress_) {
        result.failures.append({QStringLiteral("cover-cleanup"),
                                QStringLiteral("Cover cleanup is already running.")});
        return result;
    }
    cleanupInProgress_ = true;
    ++generation_;
    visible_.clear();
    prefetch_.clear();
    queued_.clear();
    singleRequests_.clear();
    cooldowns_.clear();
    attempts_.clear();
    QList<quint64> activeIds;
    activeIds.reserve(active_.size());
    for (const auto &active : std::as_const(active_)) activeIds.append(active.id);
    active_.clear();
    for (const auto id : std::as_const(activeIds)) downloader_.Cancel(id);

    QString error;
    if (!cache_.Clear(result.removedEntries, error)) {
        result.failures.append({QStringLiteral("cover-metadata"), error});
    }
    entries_.clear();
    error.clear();
    if (!files_.Clear(result.removedFiles, error)) {
        result.failures.append({QStringLiteral("cover-files"), error});
    }
    cleanupInProgress_ = false;
    emit ClearCompleted();
    return result;
}
