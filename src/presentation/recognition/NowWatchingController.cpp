#include "NowWatchingController.h"

#include <QTimer>

#include "../media/MediaPresentation.h"
#include "../../application/media/MediaTitleResolver.h"

#include <algorithm>
#include <utility>

namespace {
QString ListStatusKey(const UserListStatus status) {
    switch (status) {
    case UserListStatus::Current: return QStringLiteral("current");
    case UserListStatus::Planning: return QStringLiteral("planning");
    case UserListStatus::OnHold: return QStringLiteral("on-hold");
    case UserListStatus::Dropped: return QStringLiteral("dropped");
    case UserListStatus::Completed: return QStringLiteral("completed");
    case UserListStatus::Unknown: break;
    }
    return {};
}

void InsertText(QVariantMap &map, const QString &key, const QString &value) {
    if (!value.trimmed().isEmpty()) map.insert(key, value);
}

bool HasCoverMetadata(const Media &media) {
    return !media.CoverUrl.trimmed().isEmpty() || !media.CoverMediumUrl.trimmed().isEmpty()
           || !media.CoverLargeUrl.trimmed().isEmpty() || !media.CoverExtraLargeUrl.trimmed().isEmpty();
}
}

NowWatchingController::NowWatchingController(ActiveSessionRegistry &registry, IMediaReader &media,
                                             std::function<void(const QString &)> warning, QObject *parent)
    : QObject(parent), registry_(registry), media_(media), warning_(std::move(warning)) {
    // Registry changes arrive inside plugin callbacks; the UI refreshes once they return.
    registry_.setChangedCallback([this] { scheduleRefresh(); });
}

NowWatchingController::~NowWatchingController() {
    // The registry outlives the controller; never leave it calling into a destroyed object.
    registry_.setChangedCallback({});
}

void NowWatchingController::ConfigurePreferredTitle(const QString &key) {
    preferredTitleKey_ = key;
    Refresh();
}

void NowWatchingController::SetCoverSource(std::function<QString(int)> coverSource) {
    coverSource_ = std::move(coverSource);
    Refresh();
}

void NowWatchingController::SetPluginNames(std::function<QString(const QString &)> names) {
    pluginNames_ = std::move(names);
    Refresh();
}

QString NowWatchingController::PluginName(const QString &pluginId) const {
    return pluginNames_ ? pluginNames_(pluginId) : pluginId;
}

void NowWatchingController::SelectSession(const QString &key) {
    for (const auto &entry : sessions_) {
        if (entry.toMap().value(QStringLiteral("key")).toString() == key) {
            selectedKey_ = key;
            Refresh();
            return;
        }
    }
}

void NowWatchingController::ReportCoverLoadFailure(const int mediaId) {
    if (mediaId <= 0 || coverLoadFailureWarned_.contains(mediaId)) return;
    coverLoadFailureWarned_.insert(mediaId);
    if (warning_) {
        warning_(QStringLiteral("Now watching could not load the cached cover for media %1; using the placeholder.")
                     .arg(mediaId));
    }
    emit coverLoadFailed(mediaId);
}

void NowWatchingController::InvalidateLibrary() {
    libraryLoaded_ = false;
    library_.clear();
    lookedUpIds_.clear();
    scheduleRefresh();
}

void NowWatchingController::scheduleRefresh() {
    // A burst of registry changes (one Plex poll, pause + details) becomes a single refresh.
    if (refreshScheduled_) return;
    refreshScheduled_ = true;
    QTimer::singleShot(0, this, [this] {
        refreshScheduled_ = false;
        Refresh();
    });
}

void NowWatchingController::loadLibraryIfNeeded(const QList<ActiveSession> &active) {
    QSet<int> needed;
    for (const auto &entry : active) {
        if (entry.candidate.mediaId()) needed.insert(*entry.candidate.mediaId());
    }
    const bool missing = std::any_of(needed.cbegin(), needed.cend(), [this](const int id) {
        return !library_.contains(id) && !lookedUpIds_.contains(id);
    });
    if (needed.isEmpty() || (libraryLoaded_ && !missing)) return;
    QList<Media> media;
    QString error;
    if (!media_.readAll(media, error)) {
        if (!readFailureWarned_ && warning_) {
            warning_(QStringLiteral("Now watching could not read the local library: %1").arg(error));
        }
        readFailureWarned_ = true;
        return;
    }
    readFailureWarned_ = false;
    library_.clear();
    for (const auto &item : media) library_.insert(item.Id, item);
    lookedUpIds_ = needed;
    libraryLoaded_ = true;
}

void NowWatchingController::Refresh() {
    const auto active = registry_.sessions();
    QSet<int> activeMediaIds;
    for (const auto &entry : active) {
        if (entry.candidate.mediaId()) activeMediaIds.insert(*entry.candidate.mediaId());
    }
    requestedCovers_.intersect(activeMediaIds);
    loadLibraryIfNeeded(active);
    const auto &library = library_;

    // The selected session survives while it is open; otherwise the most recent one is shown.
    const bool selectionAlive = std::any_of(active.cbegin(), active.cend(), [this](const ActiveSession &entry) {
        return entry.session.id.key() == selectedKey_;
    });
    if (!selectionAlive) selectedKey_ = active.isEmpty() ? QString() : active.last().session.id.key();

    sessions_.clear();
    current_.clear();
    for (const auto &entry : active) {
        auto card = buildCurrent(entry, library);
        const auto key = entry.session.id.key();
        const auto title = card.value(QStringLiteral("animeTitle"), card.value(QStringLiteral("sourceTitle"))).toString();
        card.insert(QStringLiteral("key"), key);
        card.insert(QStringLiteral("label"), QStringLiteral("%1 · %2 · %3").arg(title, card.value(QStringLiteral("user")).toString(),
                                                                                PluginName(entry.session.id.pluginId())));
        card.insert(QStringLiteral("selected"), key == selectedKey_);
        if (key == selectedKey_) current_ = card;
        sessions_.append(card);
    }
    emit changed();
}

QVariantMap NowWatchingController::buildCurrent(const ActiveSession &entry, const QHash<int, Media> &library) {
    QVariantMap card;
    const auto &details = entry.session.details;
    const auto &candidate = entry.candidate;
    const auto mediaId = candidate.mediaId();
    const bool associated = mediaId.has_value() && library.contains(*mediaId);
    card.insert(QStringLiteral("associated"), associated);
    if (associated) {
        const auto &media = library.value(*mediaId);
        card.insert(QStringLiteral("animeTitle"), ResolveMediaTitle(media, preferredTitleKey_));
        card.insert(QStringLiteral("progress"), FormatProgress(media.ConsumedChapters, media.TotalChapters));
        if (coverSource_) {
            const auto coverSource = coverSource_(media.Id);
            if (!coverSource.trimmed().isEmpty()) {
                card.insert(QStringLiteral("coverUrl"), coverSource);
                requestedCovers_.remove(media.Id);
                missingCoverMetadataWarned_.remove(media.Id);
                coverLoadFailureWarned_.remove(media.Id);
            } else if (HasCoverMetadata(media) && !requestedCovers_.contains(media.Id)) {
                requestedCovers_.insert(media.Id);
                emit coverRequested(media.Id);
            } else if (warning_ && !HasCoverMetadata(media) && !missingCoverMetadataWarned_.contains(media.Id)) {
                missingCoverMetadataWarned_.insert(media.Id);
                warning_(QStringLiteral("Now watching found no cover metadata for media %1; using the placeholder.")
                             .arg(media.Id));
            }
        }
        card.insert(QStringLiteral("mediaId"), media.Id);
        InsertText(card, QStringLiteral("animeSynopsis"), media.Synopsis);
        InsertText(card, QStringLiteral("listStatus"), ListStatusKey(media.ListStatus));
        card.insert(QStringLiteral("details"),
                    PresentMediaDetails(media, card.value(QStringLiteral("animeTitle")).toString(),
                                        card.value(QStringLiteral("coverUrl")).toString()));
    }
    if (candidate.season()) card.insert(QStringLiteral("season"), *candidate.season());
    if (candidate.episode()) card.insert(QStringLiteral("episode"), *candidate.episode());
    InsertText(card, QStringLiteral("specialLabel"), candidate.specialLabel());
    card.insert(QStringLiteral("singleEpisode"), candidate.isSingleEpisode());
    card.insert(QStringLiteral("movie"), candidate.isMovie());
    InsertText(card, QStringLiteral("sourceTitle"), details.sourceTitle.isEmpty() ? candidate.title() : details.sourceTitle);
    InsertText(card, QStringLiteral("episodeTitle"), details.title);
    InsertText(card, QStringLiteral("summary"), details.summary);
    if (details.durationSeconds && *details.durationSeconds > 0) {
        card.insert(QStringLiteral("duration"), QStringLiteral("%1 min").arg((*details.durationSeconds + 30) / 60));
    }
    if (details.airDate && details.airDate->isValid()) {
        card.insert(QStringLiteral("airDate"), details.airDate->toString(QStringLiteral("dd/MM/yyyy")));
    }
    card.insert(QStringLiteral("source"), PluginName(entry.session.id.pluginId()));
    // Reported by the player; the card stays active while paused.
    card.insert(QStringLiteral("paused"), entry.state == PlaybackState::Paused);
    // Names the player reported win; ids are only shown when no name exists.
    const auto &session = entry.session;
    InsertText(card, QStringLiteral("user"), session.userName.isEmpty() ? session.userId : session.userName);
    InsertText(card, QStringLiteral("device"), session.deviceName.isEmpty() ? session.deviceId : session.deviceName);
    return card;
}
