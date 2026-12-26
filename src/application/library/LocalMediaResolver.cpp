#include "LocalMediaResolver.h"

#include <QRegularExpression>

namespace {
QString OrdinalFor(const int number) {
    const auto lastTwoDigits = number % 100;
    const auto lastDigit = number % 10;
    if (lastTwoDigits >= 11 && lastTwoDigits <= 13) return QStringLiteral("%1th").arg(number);
    if (lastDigit == 1) return QStringLiteral("%1st").arg(number);
    if (lastDigit == 2) return QStringLiteral("%1nd").arg(number);
    if (lastDigit == 3) return QStringLiteral("%1rd").arg(number);
    return QStringLiteral("%1th").arg(number);
}

QString RomanFor(const int number) {
    static const QStringList numerals{QStringLiteral("ii"), QStringLiteral("iii"), QStringLiteral("iv"),
                                      QStringLiteral("v"), QStringLiteral("vi"), QStringLiteral("vii"),
                                      QStringLiteral("viii"), QStringLiteral("ix"), QStringLiteral("x")};
    return number >= 2 && number <= 10 ? numerals.at(number - 2) : QString();
}

// Season markers a catalog title can carry after the base title, already normalized, in priority order.
QStringList SeasonSuffixes(const int season) {
    QStringList suffixes{QStringLiteral("%1 season").arg(OrdinalFor(season)),
                         QStringLiteral("season %1").arg(season),
                         QStringLiteral("s%1").arg(season),
                         QStringLiteral("part %1").arg(season)};
    if (!RomanFor(season).isEmpty()) suffixes.append(RomanFor(season));
    suffixes.append(QString::number(season));
    return suffixes;
}

bool TitleEndsWithSeasonMarker(const QString &normalizedTitle, const int season) {
    for (const auto &suffix : SeasonSuffixes(season)) {
        if (normalizedTitle.endsWith(QLatin1Char(' ') + suffix)) return true;
    }
    return false;
}

// Single-episode media a file without an episode number can be. A numbered part ("Part 2") is only its own entry,
// never the media with the plain title, which would complete another movie or complete one after half of it.
QList<int> FindFilms(const LocalFileRecognition &recognition, const LocalMediaCatalogIndex &index) {
    const auto title = LocalMediaCatalogIndex::NormalizeTitle(recognition.extractedTitle);
    QStringList candidates;
    if (!recognition.season.has_value()) {
        candidates.append(title);
        // "Akira 1988": the release year, unless the whole text is a known title.
        static const QRegularExpression year(QStringLiteral(R"( (?:19|20)\d{2}$)"));
        auto withoutYear = title;
        if (withoutYear.remove(year) != title) candidates.append(withoutYear);
    } else if (TitleEndsWithSeasonMarker(title, *recognition.season)) {
        candidates.append(title);
    } else {
        for (const auto &suffix : SeasonSuffixes(*recognition.season)) {
            candidates.append(title + QLatin1Char(' ') + suffix);
        }
    }
    for (const auto &candidate : candidates) {
        const auto films = index.findSingleEpisodeAnime(candidate);
        if (!films.isEmpty()) return films;
    }
    return {};
}

LocalMediaMatch Associated(const int mediaId, const int episode) {
    return {.state = LocalRecognitionState::Associated, .mediaId = mediaId, .episode = episode};
}
}

LocalMediaMatch LocalMediaResolver::resolve(const LocalFileRecognition &recognition,
                                            const QList<Media> &catalog) const {
    return resolve(recognition, LocalMediaCatalogIndex(catalog));
}

LocalMediaMatch LocalMediaResolver::resolve(const LocalFileRecognition &recognition,
                                            const LocalMediaCatalogIndex &index,
                                            const QString &absoluteFilePath) const {
    LocalMediaMatch result;
    const auto hasValidEpisode = recognition.episode.has_value() && recognition.episode.value() > 0;
    const auto folderMatches = absoluteFilePath.isEmpty() ? QList<int>() : index.findByFolder(absoluteFilePath);
    if (!folderMatches.isEmpty()) {
        const auto isOnlyEpisode = recognition.missingEpisode && folderMatches.size() == 1
            && index.isSingleEpisode(folderMatches.first())
            // Parts and files of subfolders (extras) are the movie only when their title says so.
            && ((!recognition.season.has_value() && index.isDirectlyInMediaFolder(absoluteFilePath))
                || FindFilms(recognition, index).contains(folderMatches.first()));
        if (!hasValidEpisode && !isOnlyEpisode) {
            result.state = LocalRecognitionState::Ambiguous;
            result.diagnostic = QStringLiteral("The recognized local file does not contain one valid episode number.");
        } else if (folderMatches.size() > 1) {
            result.state = LocalRecognitionState::Ambiguous;
            result.diagnostic = QStringLiteral("Multiple catalog media share the folder of the local file.");
        } else {
            result = Associated(folderMatches.first(), isOnlyEpisode ? 1 : *recognition.episode);
        }
        return result;
    }
    if (recognition.missingEpisode) {
        // A file without a number can only be the whole work: a movie, OVA or special with its own entry.
        const auto films = FindFilms(recognition, index);
        if (films.size() == 1) return Associated(films.first(), 1);
        if (films.size() > 1) {
            result.state = LocalRecognitionState::Ambiguous;
            result.diagnostic = QStringLiteral("Multiple single-episode media match the extracted local title.");
            return result;
        }
    }
    if (recognition.state != LocalRecognitionState::Recognized) {
        result.state = recognition.state == LocalRecognitionState::Ambiguous
            ? LocalRecognitionState::Ambiguous
            : recognition.state == LocalRecognitionState::Unsupported
                ? LocalRecognitionState::Unsupported
                : LocalRecognitionState::Unrecognized;
        result.diagnostic = QStringLiteral("The local recognition result is not eligible for association.");
        return result;
    }
    if (!hasValidEpisode) {
        result.state = LocalRecognitionState::Ambiguous;
        result.diagnostic = QStringLiteral("The recognized local file does not contain one valid episode number.");
        return result;
    }

    if (recognition.season == 0) {
        result.state = LocalRecognitionState::Ambiguous;
        result.diagnostic = QStringLiteral("Season 0 holds specials, not numbered episodes.");
        return result;
    }

    const auto title = LocalMediaCatalogIndex::NormalizeTitle(recognition.extractedTitle);
    if (title.isEmpty()) {
        result.state = LocalRecognitionState::Unrecognized;
        result.diagnostic = QStringLiteral("The recognized local title is empty.");
        return result;
    }
    QList<int> matches;
    const auto season = recognition.season.value_or(1);
    if (season > 1 && !TitleEndsWithSeasonMarker(title, season)) {
        // A later season never falls back to the plain title, which belongs to the first season.
        // The first key that matches anything decides; one media wins, several are ambiguous.
        for (const auto &suffix : SeasonSuffixes(season)) {
            matches = index.findAnime(LocalMediaCatalogIndex::NormalizeTitle(title + QLatin1Char(' ') + suffix));
            if (!matches.isEmpty()) break;
        }
        if (matches.isEmpty()) {
            result.state = LocalRecognitionState::Ambiguous;
            result.diagnostic = QStringLiteral("No catalog media matches the extracted title for season %1.").arg(season);
            return result;
        }
    } else {
        // Only anime files reach this point, so manga/novel entries with the same title are not candidates.
        matches = index.findAnime(title);
    }
    if (matches.isEmpty()) {
        result.state = LocalRecognitionState::Unrecognized;
        result.diagnostic = QStringLiteral("No catalog media matches the extracted local title.");
        return result;
    }
    if (matches.size() != 1) {
        result.state = LocalRecognitionState::Ambiguous;
        result.diagnostic = QStringLiteral("Multiple catalog media match the extracted local title.");
        return result;
    }
    return Associated(matches.first(), *recognition.episode);
}
