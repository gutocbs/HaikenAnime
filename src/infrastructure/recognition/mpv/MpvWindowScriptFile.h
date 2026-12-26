#ifndef HAIKENANIME_MPVWINDOWSCRIPTFILE_H
#define HAIKENANIME_MPVWINDOWSCRIPTFILE_H

#include "IMpvWindowScript.h"

/// Folders that decide where mpv reads its configuration.
struct MpvConfigurationFolders final {
    /// MPV_HOME; wins over everything when set.
    QString mpvHome;
    /// APPDATA; used when mpv has no portable_config folder next to it.
    QString appData;

    [[nodiscard]] static MpvConfigurationFolders FromEnvironment();
};

/// Keeps the script in the "scripts" folder of mpv. Never touches a file that HaikenAnime did not write.
class MpvWindowScriptFile final : public IMpvWindowScript {
public:
    static inline const QString FileName = QStringLiteral("haikenanime.lua");

    explicit MpvWindowScriptFile(MpvConfigurationFolders folders);

    bool Install(const QString &executable, QString &error) override;
    bool Remove(const QString &executable, QString &error) override;

private:
    [[nodiscard]] QString FolderOf(const QString &executable) const;

    MpvConfigurationFolders folders_;
    /// Where the script was installed last, so changing the executable does not leave it behind.
    QString installedPath_;
};

#endif // HAIKENANIME_MPVWINDOWSCRIPTFILE_H
