// Stands in for crunchyroll-bridge. The first argument chooses the behavior and the second one is its value.
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcessEnvironment>
#include <QString>
#include <QThread>

#include <cstdio>
#include <iostream>
#include <string>

namespace {
void Write(const QByteArray &bytes) {
    std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout);
    std::fflush(stdout);
}

QByteArray Line(const QJsonObject &message) {
    return QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
}

QJsonObject Login(const QString &token, const QString &deviceId, const QString &name) {
    return {{"session", QJsonObject{{"token", token}, {"deviceId", deviceId}}},
            {"profile", QJsonObject{{"id", "profile-1"}, {"name", name}}}};
}

QJsonObject History() {
    const QJsonObject episode{{"contentId", "GEPISODE"}, {"kind", "episode"},
                              {"seriesTitle", QString::fromUtf8("進撃の巨人")}, {"seasonTitle", "Season 1"},
                              {"title", QString::fromUtf8("二千年後の君へ")}, {"seasonNumber", 1}, {"episodeNumber", 1},
                              {"displayNumber", "1"}, {"sequenceNumber", 1.0}, {"durationSeconds", 1440},
                              {"playheadSeconds", 730}, {"fullyWatched", false},
                              {"datePlayed", "2026-12-25T20:00:00Z"}};
    const QJsonObject movie{{"contentId", "GMOVIE"}, {"kind", "movie"}, {"seriesTitle", "Movie"},
                            {"seasonTitle", ""}, {"title", "Movie"}, {"seasonNumber", QJsonValue::Null},
                            {"episodeNumber", QJsonValue::Null}, {"displayNumber", ""},
                            {"sequenceNumber", QJsonValue::Null}, {"durationSeconds", QJsonValue::Null},
                            {"playheadSeconds", 10}, {"fullyWatched", true}, {"datePlayed", "2026-12-24T20:00:00Z"}};
    return {{"items", QJsonArray{episode, movie}},
            {"session", QJsonObject{{"token", "renewed-token"}, {"deviceId", "device"}}}};
}

bool IsVisibleOutside(const QString &secret, const QStringList &arguments) {
    if (arguments.join(' ').contains(secret)) return true;
    return QProcessEnvironment::systemEnvironment().toStringList().join('\n').contains(secret);
}
}

int main(int argc, char *argv[]) {
    QStringList arguments;
    for (int index = 1; index < argc; ++index) arguments.append(QString::fromLocal8Bit(argv[index]));
    const auto mode = arguments.value(0);
    // Held while the process lives, so a test can tell whether it is still running.
    QLockFile alive(arguments.value(1));
    if (mode == "ignore-exit" && !alive.tryLock()) return 1;

    std::string text;
    while (std::getline(std::cin, text)) {
        const auto request = QJsonDocument::fromJson(QByteArray::fromStdString(text)).object();
        const auto method = request["method"].toString();
        const auto reply = [&](const QJsonObject &result) { Write(Line({{"id", request["id"]}, {"result", result}})); };
        if (method == "hello") {
            reply({{"protocol", mode == "old-protocol" ? 99 : 1}, {"version", "test"}});
        } else if (method == "login") {
            if (mode == "silent") QThread::msleep(300);
            reply(Login("new-token", "device", "Ana"));
        } else if (method == "resume") {
            const auto session = request["params"]["session"];
            const auto token = session["token"].toString();
            reply(Login(token, session["deviceId"].toString(), IsVisibleOutside(token, arguments) ? "visible" : "Ana"));
        } else if (method == "history") {
            if (mode == "silent") continue;
            if (mode == "garbage") {
                Write("not json\n");
            } else if (mode == "crash") {
                std::fputs("private detail", stderr);
                return 3;
            } else if (mode == "error") {
                Write(Line({{"id", request["id"]}, {"error", QJsonObject{{"code", arguments.value(1)}}}}));
            } else if (mode == "incomplete") {
                reply({{"items", QJsonArray{QJsonObject{{"contentId", "GEPISODE"}}}}});
            } else {
                Write(Line({{"id", 987654}, {"result", QJsonObject{}}}));
                const auto line = Line({{"id", request["id"]}, {"result", History()}});
                // The first byte of a three-byte character goes alone in the first part.
                const auto split = mode == "split" ? line.indexOf(QByteArray("進")) + 1 : line.size();
                Write(line.first(split));
                if (split < line.size()) QThread::msleep(50);
                Write(line.sliced(split));
            }
        } else if (method == "shutdown") {
            break;
        }
    }
    while (mode == "ignore-exit") QThread::sleep(1);
    return 0;
}
