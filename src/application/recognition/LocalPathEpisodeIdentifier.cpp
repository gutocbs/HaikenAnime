#include "LocalPathEpisodeIdentifier.h"

#include <QFileInfo>

#include <utility>

LocalPathEpisodeIdentifier::LocalPathEpisodeIdentifier(ILocalEpisodeReader &library,
                                                       const ILocalFileRecognizer &recognizer,
                                                       std::function<void(const QString &)> warning)
    : library_(library), recognizer_(recognizer), warning_(std::move(warning)) {}

EpisodeCandidate LocalPathEpisodeIdentifier::Identify(const QString &path) const {
    LocalEpisode known;
    QString error;
    if (library_.FindByPath(path, known, error)) {
        const auto associated = EpisodeCandidate::create({}, known.mediaId, std::nullopt, known.episode, 1.0);
        if (associated) return *associated;
    }
    if (!error.isEmpty() && warning_) {
        warning_(QStringLiteral("The local library could not be read: %1").arg(error));
    }
    const QFileInfo file(path);
    const auto name = recognizer_.recognize(file.fileName());
    // A numbered part without an episode ("Part 2") is not the whole movie, so it keeps its full name.
    const bool isMovie = name.missingEpisode && !name.season;
    if (name.state == LocalRecognitionState::Recognized || isMovie) {
        const auto candidate = EpisodeCandidate::create({.title = name.extractedTitle,
                                                         .season = name.season,
                                                         .episode = name.episode,
                                                         .isMovie = isMovie,
                                                         .confidence = 1.0});
        if (candidate) return *candidate;
    }
    const auto title = file.completeBaseName().trimmed();
    return EpisodeCandidate::create({.title = title.isEmpty() ? file.fileName() : title, .confidence = 1.0}).value();
}
