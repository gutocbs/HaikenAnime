#ifndef HAIKENANIME_CRUNCHYROLLTYPES_H
#define HAIKENANIME_CRUNCHYROLLTYPES_H

#include <QDateTime>
#include <QList>
#include <QString>

#include <optional>

enum class CrunchyrollKind { Episode, Movie, Unknown };

/// One watch history entry, with titles and numbers exactly as Crunchyroll reports them.
struct CrunchyrollHistoryItem final {
    QString contentId;
    CrunchyrollKind kind = CrunchyrollKind::Unknown;
    QString seriesTitle;
    QString seasonTitle;
    QString title;
    /// Original number as text, e.g. "13.5" or "SP1".
    QString displayNumber;
    std::optional<int> seasonNumber;
    /// Empty for movies and for specials without an integer number.
    std::optional<int> episodeNumber;
    std::optional<int> durationSeconds;
    std::optional<double> sequenceNumber;
    int playheadSeconds = 0;
    bool fullyWatched = false;
    QDateTime datePlayed;
};

/// What restores a login without asking again. Secret: never log or show it.
struct CrunchyrollSession final {
    QString token;
    QString deviceId;

    friend bool operator==(const CrunchyrollSession &, const CrunchyrollSession &) = default;
};

struct CrunchyrollProfile final {
    QString id;
    QString name;
};

struct CrunchyrollLogin final {
    CrunchyrollSession session;
    CrunchyrollProfile profile;
};

struct CrunchyrollHistory final {
    QList<CrunchyrollHistoryItem> items;
    /// Present only when the token changed and has to be stored again.
    std::optional<CrunchyrollSession> session;
};

enum class CrunchyrollError {
    None,
    LoginCancelled,
    WebViewUnavailable,
    NotAuthenticated,
    Unauthorized,
    Network,
    RateLimited,
    Blocked,
    InvalidResponse,
    Internal,
    BridgeMissing,
    BridgeIncompatible,
    BridgeCrashed,
};

#endif // HAIKENANIME_CRUNCHYROLLTYPES_H
