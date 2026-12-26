#ifndef HAIKENANIME_IMPVWINDOWSCRIPT_H
#define HAIKENANIME_IMPVWINDOWSCRIPT_H

#include <QString>

/// The script that makes every mpv window open a pipe HaikenAnime can observe.
class IMpvWindowScript {
public:
    virtual ~IMpvWindowScript() = default;

    /// Puts the current script where the given mpv loads it; does nothing when it is already there.
    virtual bool Install(const QString &executable, QString &error) = 0;
    /// Removes what Install wrote.
    virtual bool Remove(const QString &executable, QString &error) = 0;
};

#endif // HAIKENANIME_IMPVWINDOWSCRIPT_H
