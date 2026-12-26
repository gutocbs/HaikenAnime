#ifndef HAIKENANIME_LOCALPATHEPISODEIDENTIFIER_H
#define HAIKENANIME_LOCALPATHEPISODEIDENTIFIER_H

#include <QString>

#include <optional>

#include "../../domain/recognition/EpisodeCandidate.h"
#include "../library/ILocalEpisodeReader.h"
#include "../library/ILocalFileRecognizer.h"
#include "../media/IMediaReader.h"

/// Finds the anime episode of a file some player opened: the association of the local library first,
/// otherwise the file name compared with the catalog.
class LocalPathEpisodeIdentifier final {
public:
    LocalPathEpisodeIdentifier(ILocalEpisodeReader &library, const ILocalFileRecognizer &recognizer, IMediaReader &catalog);

    /// Empty when the file is not a known anime. People open any video in a player, so the reason and the
    /// file name are not reported to anyone.
    [[nodiscard]] std::optional<EpisodeCandidate> Identify(const QString &path) const;

private:
    ILocalEpisodeReader &library_;
    const ILocalFileRecognizer &recognizer_;
    IMediaReader &catalog_;
};

#endif // HAIKENANIME_LOCALPATHEPISODEIDENTIFIER_H
