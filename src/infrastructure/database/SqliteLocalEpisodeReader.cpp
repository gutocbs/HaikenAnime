#include "SqliteLocalEpisodeReader.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>

#include "SqliteQueries.h"
#include "SqlQueryStore.h"

#include <utility>

SqliteLocalEpisodeReader::SqliteLocalEpisodeReader(QSqlDatabase database) : database_(std::move(database)) {}

bool SqliteLocalEpisodeReader::readAvailableEpisodeCount(int mediaId, int &count, QString &error) {
    count = 0; error.clear();
    if (mediaId <= 0) {
        error = QStringLiteral("Counting local episodes requires a valid media id.");
        return false;
    }
    QString querySource;
    if (!SqlQueryStore::loadSource(SqliteQueries::ReadAvailableEpisodeCount, querySource, error)) return false;
    QSqlQuery query(database_);
    if (!query.prepare(querySource)) { error = query.lastError().text(); return false; }
    query.bindValue(QStringLiteral(":media_id"), mediaId);
    if (!query.exec()) { error = query.lastError().text(); return false; }
    if (!query.next()) {
        error = QStringLiteral("The local episode count query returned no row.");
        return false;
    }
    count = query.value(0).toInt(); return true;
}

bool SqliteLocalEpisodeReader::readNextEpisode(int mediaId, int consumedEpisode,
                                               LocalEpisode &episode, QString &error) {
    error.clear();
    episode = {};
    if (mediaId <= 0 || consumedEpisode < 0 || !database_.isValid() || !database_.isOpen()) {
        error = QStringLiteral("Invalid local episode reader input or database connection.");
        return false;
    }
    QString querySource;
    if (!SqlQueryStore::loadSource(SqliteQueries::ReadNextLocalEpisode, querySource, error)) return false;
    QSqlQuery query(database_);
    if (!query.prepare(querySource)) {
        error = query.lastError().text();
        return false;
    }
    query.bindValue(QStringLiteral(":media_id"), mediaId);
    query.bindValue(QStringLiteral(":consumed_episode"), consumedEpisode);
    if (!query.exec()) {
        error = query.lastError().text();
        return false;
    }
    if (!query.next()) return false;
    episode.mediaId = query.value(0).toInt();
    episode.episode = query.value(1).toInt();
    episode.path = query.value(2).toString();
    if (episode.mediaId <= 0 || episode.episode <= consumedEpisode || episode.path.isEmpty()) {
        error = QStringLiteral("The next local episode query returned invalid data.");
        episode = {};
        return false;
    }
    return true;
}

bool SqliteLocalEpisodeReader::FindByPath(const QString &path, LocalEpisode &episode, QString &error) {
    error.clear();
    episode = {};
    const auto wanted = QDir::cleanPath(QDir::fromNativeSeparators(path));
    QString querySource;
    if (!SqlQueryStore::loadSource(SqliteQueries::ReadAssociatedFilesByName, querySource, error)) return false;
    QSqlQuery query(database_);
    if (!query.prepare(querySource)) {
        error = query.lastError().text();
        return false;
    }
    query.bindValue(QStringLiteral(":file_name"), QFileInfo(wanted).fileName());
    if (!query.exec()) {
        error = query.lastError().text();
        return false;
    }
    while (query.next()) {
        const auto stored = query.value(2).toString();
        if (QDir::cleanPath(QDir::fromNativeSeparators(stored)).compare(wanted, Qt::CaseInsensitive) != 0) continue;
        episode = {.mediaId = query.value(0).toInt(), .episode = query.value(1).toInt(), .path = stored};
        return episode.mediaId > 0 && episode.episode > 0;
    }
    return false;
}
