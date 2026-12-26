#ifndef HAIKENANIME_EPISODECANDIDATE_H
#define HAIKENANIME_EPISODECANDIDATE_H

#include <QString>
#include <QStringList>

#include <optional>

/// Everything a recognizer or the library association can say about what is playing.
struct EpisodeCandidateData final {
    QString title;
    std::optional<int> mediaId;
    std::optional<int> season;
    /// Empty for movies and for specials without an integer number; never rounded or guessed.
    std::optional<int> episode;
    /// Number of a special exactly as the source shows it, e.g. "13.5" or "SP1". Display only.
    QString specialLabel;
    /// Titles of this item itself, in matching order, tried before the main title. Not persisted.
    QStringList specificTitles;
    /// A movie is never associated with a series. Not persisted.
    bool isMovie = false;
    /// The associated media has exactly one episode. Filled by the association; not persisted.
    bool isSingleEpisode = false;
    double confidence = 0.0;
};

/// Episode, movie or special a playback session is believed to show, with the recognizer's confidence (0..1).
class EpisodeCandidate final {
public:
    /// Returns a candidate only when the episode, if present, is >= 1, the confidence is within [0, 1]
    /// and either a non-blank title or a media id identifies the series.
    [[nodiscard]] static std::optional<EpisodeCandidate> create(EpisodeCandidateData data);
    [[nodiscard]] static std::optional<EpisodeCandidate> create(const QString &title,
                                                                std::optional<int> mediaId,
                                                                std::optional<int> season,
                                                                int episode,
                                                                double confidence);

    [[nodiscard]] const QString &title() const { return m_data.title; }
    [[nodiscard]] std::optional<int> mediaId() const { return m_data.mediaId; }
    [[nodiscard]] std::optional<int> season() const { return m_data.season; }
    [[nodiscard]] std::optional<int> episode() const { return m_data.episode; }
    [[nodiscard]] const QString &specialLabel() const { return m_data.specialLabel; }
    [[nodiscard]] const QStringList &specificTitles() const { return m_data.specificTitles; }
    [[nodiscard]] bool isMovie() const { return m_data.isMovie; }
    [[nodiscard]] bool isSingleEpisode() const { return m_data.isSingleEpisode; }
    [[nodiscard]] double confidence() const { return m_data.confidence; }
    /// All fields, to derive another candidate from this one.
    [[nodiscard]] const EpisodeCandidateData &data() const { return m_data; }
    /// Identifies the episode independently of confidence: media id when known, otherwise the
    /// case-folded title; without a number, the special label and the first specific title tell items apart.
    [[nodiscard]] QString episodeKey() const;

private:
    explicit EpisodeCandidate(EpisodeCandidateData data);

    EpisodeCandidateData m_data;
};

#endif // HAIKENANIME_EPISODECANDIDATE_H
