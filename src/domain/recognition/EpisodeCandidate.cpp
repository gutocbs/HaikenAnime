#include "EpisodeCandidate.h"

#include <utility>

EpisodeCandidate::EpisodeCandidate(EpisodeCandidateData data) : m_data(std::move(data)) {}

std::optional<EpisodeCandidate> EpisodeCandidate::create(EpisodeCandidateData data) {
    data.title = data.title.trimmed();
    data.specialLabel = data.specialLabel.trimmed();
    for (auto &title : data.specificTitles) title = title.trimmed();
    data.specificTitles.removeAll(QString());
    if (data.episode.value_or(1) < 1 || data.confidence < 0.0 || data.confidence > 1.0) return std::nullopt;
    if (data.title.isEmpty() && !data.mediaId.has_value()) return std::nullopt;
    return EpisodeCandidate(std::move(data));
}

std::optional<EpisodeCandidate> EpisodeCandidate::create(const QString &title, const std::optional<int> mediaId,
                                                         const std::optional<int> season, const int episode,
                                                         const double confidence) {
    return create({.title = title, .mediaId = mediaId, .season = season, .episode = episode, .confidence = confidence});
}

QString EpisodeCandidate::episodeKey() const {
    const auto series = m_data.mediaId.has_value() ? QStringLiteral("media:%1").arg(*m_data.mediaId)
                                                   : QStringLiteral("title:%1").arg(m_data.title.toCaseFolded());
    const auto season = m_data.season.has_value() ? QString::number(*m_data.season) : QStringLiteral("-");
    const auto item = m_data.episode.has_value()
        ? QStringLiteral("e%1").arg(*m_data.episode)
        : QStringLiteral("x%1|%2").arg(m_data.specialLabel, m_data.specificTitles.value(0).toCaseFolded());
    return QStringLiteral("%1|s%2|%3").arg(series, season, item);
}
