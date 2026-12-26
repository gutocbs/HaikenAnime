#ifndef HAIKENANIME_LOCALPATHEPISODEIDENTIFIER_H
#define HAIKENANIME_LOCALPATHEPISODEIDENTIFIER_H

#include <QString>

#include <functional>

#include "../../domain/recognition/EpisodeCandidate.h"
#include "../library/ILocalEpisodeReader.h"
#include "../library/ILocalFileRecognizer.h"

/// Tells what a file opened in some player is: the association of the local library first, otherwise what
/// its name says. The recognition then compares the name with the catalog.
class LocalPathEpisodeIdentifier final {
public:
    /// `warning` receives why the library could not be read; optional.
    LocalPathEpisodeIdentifier(ILocalEpisodeReader &library, const ILocalFileRecognizer &recognizer,
                               std::function<void(const QString &)> warning = {});

    /// Always answers: a name that cannot be read as an episode or a movie becomes the title as it is.
    [[nodiscard]] EpisodeCandidate Identify(const QString &path) const;

private:
    ILocalEpisodeReader &library_;
    const ILocalFileRecognizer &recognizer_;
    std::function<void(const QString &)> warning_;
};

#endif // HAIKENANIME_LOCALPATHEPISODEIDENTIFIER_H
