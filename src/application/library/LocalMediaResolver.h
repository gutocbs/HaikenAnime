#ifndef HAIKENANIME_LOCALMEDIARESOLVER_H
#define HAIKENANIME_LOCALMEDIARESOLVER_H

#include "LocalFileRecognitionTypes.h"
#include "LocalMediaCatalogIndex.h"
#include "../../domain/media/Media.h"

#include <QList>
#include <QStringList>

struct LocalMediaMatch final {
    LocalRecognitionState state = LocalRecognitionState::Unrecognized;
    int mediaId = 0;
    /// Set with an association: the recognized number, or 1 for the file of a single-episode media.
    std::optional<int> episode;
    QString diagnostic;
};

/// The two titles of a name such as "Kimi no Na wa (Your Name)". Empty when the parentheses hold something
/// else, such as a year, a format or a season, which tells one work from another.
[[nodiscard]] QStringList SplitAlternativeTitles(const QString &title);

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
