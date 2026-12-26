#include "MpvWindowPipes.h"

#include <QRegularExpression>

#include <windows.h>

QStringList ListMpvWindowPipes() {
    static const QRegularExpression name(QStringLiteral("^haikenanime-mpv-window-\\d+$"));
    QStringList pipes;
    WIN32_FIND_DATAW entry;
    const auto search = FindFirstFileW(L"\\\\.\\pipe\\*", &entry);
    if (search == INVALID_HANDLE_VALUE) return pipes;
    do {
        const auto pipe = QString::fromWCharArray(entry.cFileName);
        if (name.match(pipe).hasMatch()) pipes.append(pipe);
    } while (FindNextFileW(search, &entry));
    FindClose(search);
    return pipes;
}
