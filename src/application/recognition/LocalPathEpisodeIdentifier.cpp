#include "LocalPathEpisodeIdentifier.h"

#include <QFileInfo>

#include <utility>

#include "EpisodeRecognitionService.h"

LocalPathEpisodeIdentifier::LocalPathEpisodeIdentifier(ILocalEpisodeReader &library,
                                                       const ILocalFileRecognizer &recognizer, IMediaReader &catalog)
    : library_(library), recognizer_(recognizer), catalog_(catalog) {}

std::optional<EpisodeCandidate> LocalPathEpisodeIdentifier::Identify(const QString &path) const {
    LocalEpisode known;
    QString error;
    if (library_.FindByPath(path, known, error)) {
        return EpisodeCandidate::create({}, known.mediaId, std::nullopt, known.episode, 1.0);
    }
    const auto name = recognizer_.recognize(QFileInfo(path).fileName());
    if (name.state != LocalRecognitionState::Recognized && !name.missingEpisode) return std::nullopt;
    const auto candidate = EpisodeCandidate::create({.title = name.extractedTitle,
                                                     .season = name.season,
                                                     .episode = name.episode,
                                                     .isMovie = name.missingEpisode,
                                                     .confidence = 1.0});
    if (!candidate) return std::nullopt;
    // Files outside the library are rarely opened, so the catalog is read each time and is never outdated.
    auto resolved = CatalogEpisodeCandidateResolver(catalog_).resolve(*candidate);
    if (!resolved.mediaId()) return std::nullopt;
    return resolved;
}
