#include "MpvWindowScriptFile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

#include <utility>

namespace {
/// First words of every version of the script; a file without them belongs to someone else.
constexpr auto Signature = "-- HaikenAnime:";

bool IsOurs(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.readLine().startsWith(Signature);
}

bool RemoveScript(const QString &path, QString &error) {
    if (!QFileInfo::exists(path) || !IsOurs(path)) return true;
    QFile file(path);
    if (file.remove()) return true;
    error = file.errorString();
    return false;
}
}

MpvConfigurationFolders MpvConfigurationFolders::FromEnvironment() {
    return {.mpvHome = qEnvironmentVariable("MPV_HOME"), .appData = qEnvironmentVariable("APPDATA")};
}

MpvWindowScriptFile::MpvWindowScriptFile(MpvConfigurationFolders folders) : folders_(std::move(folders)) {}

QString MpvWindowScriptFile::FolderOf(const QString &executable) const {
    if (!folders_.mpvHome.isEmpty()) return folders_.mpvHome;
    const auto program = QStandardPaths::findExecutable(executable);
    if (!program.isEmpty()) {
        const auto portable = QFileInfo(program).dir().filePath(QStringLiteral("portable_config"));
        if (QFileInfo(portable).isDir()) return portable;
    }
    return folders_.appData.isEmpty() ? QString() : QDir(folders_.appData).filePath(QStringLiteral("mpv"));
}

bool MpvWindowScriptFile::Install(const QString &executable, QString &error) {
    error.clear();
    const auto folder = FolderOf(executable);
    if (folder.isEmpty()) {
        error = QStringLiteral("The configuration folder of mpv was not found.");
        return false;
    }
    const QDir scripts(QDir(folder).filePath(QStringLiteral("scripts")));
    const auto path = scripts.filePath(FileName);
    if (!installedPath_.isEmpty() && installedPath_ != path && !RemoveScript(installedPath_, error)) return false;

    QFile source(QStringLiteral(":/mpv/") + FileName);
    if (!source.open(QIODevice::ReadOnly)) {
        error = source.errorString();
        return false;
    }
    const auto content = source.readAll();
    if (QFile current(path); current.open(QIODevice::ReadOnly)) {
        const auto existing = current.readAll();
        if (!existing.startsWith(Signature)) {
            error = QStringLiteral("Another script already uses the name %1.").arg(FileName);
            return false;
        }
        if (existing == content) {
            installedPath_ = path;
            return true;
        }
    }
    QSaveFile file(path);
    if (!scripts.mkpath(QStringLiteral("."))) {
        error = QStringLiteral("The scripts folder of mpv could not be created.");
        return false;
    }
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() || !file.commit()) {
        error = file.errorString();
        return false;
    }
    installedPath_ = path;
    return true;
}

bool MpvWindowScriptFile::Remove(const QString &executable, QString &error) {
    error.clear();
    auto path = installedPath_;
    if (path.isEmpty()) {
        const auto folder = FolderOf(executable);
        if (folder.isEmpty()) return true;
        path = QDir(folder).filePath(QStringLiteral("scripts/") + FileName);
    }
    if (!RemoveScript(path, error)) return false;
    installedPath_.clear();
    return true;
}
