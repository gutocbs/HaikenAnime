#ifndef HAIKENANIME_LOCALMEDIARESOLVER_H
#define HAIKENANIME_LOCALMEDIARESOLVER_H

#include "LocalFileRecognitionTypes.h"
#include "LocalMediaCatalogIndex.h"
#include "../../domain/media/Media.h"

#include <QList>
#include <QSet>

#include <functional>

struct LocalMediaMatch final {
    LocalRecognitionState state = LocalRecognitionState::Unrecognized;
    int mediaId = 0;
    /// Set with an association: the recognized number, or 1 for the file of a single-episode media.
    std::optional<int> episode;
    QString diagnostic;
};

/// Compares the parts of a name that carries several titles of one work, given that nothing has the whole name.
/// "Kimi no Na wa (Your Name)": one known title is enough, unless the parentheses hold something that tells
/// one work from another, such as a year, a format or a season.
/// "Weathering With You - Tenki no Ko": two titles must belong to the same media, because a dash also
/// separates a series from the subtitle of its sequel ("Naruto - Shippuden").
/// Returns the media found; more than one means the name is ambiguous.
[[nodiscard]] QSet<int> MatchAlternativeTitles(const QString &name,
                                               const std::function<QList<int>(const QString &title)> &find);

class LocalMediaResolver final {
public:
    LocalMediaMatch resolve(const LocalFileRecognition &recognition,
                            const QList<Media> &catalog) const;
    // Preferred for batches: build the index once per catalog and reuse it for every file.
    // The media folder that contains the file wins over any title match; the episode still comes from
    // the recognition. An empty path skips the folder step.
    LocalMediaMatch resolve(const LocalFileRecognition &recognition,
                            const LocalMediaCatalogIndex &index,
                            const QString &absoluteFilePath = {}) const;
};

#endif // HAIKENANIME_LOCALMEDIARESOLVER_H
