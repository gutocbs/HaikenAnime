#ifndef HAIKENANIME_ILOCALEPISODEREADER_H
#define HAIKENANIME_ILOCALEPISODEREADER_H

#include <QString>

#include "LocalEpisode.h"

/** Reads the local files that the library associated with a media. */
class ILocalEpisodeReader {
public:
    virtual ~ILocalEpisodeReader() = default;
    virtual bool readNextEpisode(int mediaId, int consumedEpisode,
                                 LocalEpisode &episode, QString &error) = 0;
    virtual bool readAvailableEpisodeCount(int mediaId, int &count, QString &error) = 0;
    /// Finds the episode associated with a file, whatever the separators and the case of the path. False with
    /// an empty error when the library does not know the file.
    virtual bool FindByPath(const QString &path, LocalEpisode &episode, QString &error) = 0;
};

#endif
