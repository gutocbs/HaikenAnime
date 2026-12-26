#ifndef HAIKENANIME_NOWWATCHINGCONTROLLER_H
#define HAIKENANIME_NOWWATCHINGCONTROLLER_H

#include <QHash>
#include <QObject>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

#include "../../application/media/IMediaReader.h"
#include "../../application/recognition/ActiveSessionRegistry.h"

/// "Assistindo agora": the sessions being recognized right now, one shown at a time. Anime data
/// comes from the local library; episode data is whatever the plugin already reported.
class NowWatchingController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(QVariantList sessions READ sessions NOTIFY changed)
    Q_PROPERTY(QVariantMap current READ current NOTIFY changed)

public:
    NowWatchingController(ActiveSessionRegistry &registry, IMediaReader &media,
                          std::function<void(const QString &)> warning = {}, QObject *parent = nullptr);
    ~NowWatchingController() override;

    [[nodiscard]] bool active() const { return !sessions_.isEmpty(); }
    /// [{ key, label }] in start order, for the session selector.
    [[nodiscard]] QVariantList sessions() const { return sessions_; }
    [[nodiscard]] QString selectedSessionKey() const { return selectedKey_; }
    /// The selected session; optional values are absent keys, never empty strings.
    [[nodiscard]] QVariantMap current() const { return current_; }

    void ConfigurePreferredTitle(const QString &key);
    /// Cached local cover per media id; remote cover URLs are never handed to QML.
    void SetCoverSource(std::function<QString(int mediaId)> coverSource);
    /// Name shown for a plugin id; ids are shown as they are until this is set.
    void SetPluginNames(std::function<QString(const QString &pluginId)> names);
    Q_INVOKABLE void SelectSession(const QString &key);
    /// Reports that QML could not decode or open the cached cover selected for this media.
    Q_INVOKABLE void ReportCoverLoadFailure(int mediaId);
    /// Rebuilds sessions and the selected card from the registry and the library.
    void Refresh();
    /// The library changed (progress applied, synchronization): reread it on the next refresh.
    void InvalidateLibrary();

signals:
    void changed();
    void coverRequested(int mediaId);
    void coverLoadFailed(int mediaId);

private:
    [[nodiscard]] QString PluginName(const QString &pluginId) const;
    [[nodiscard]] QVariantMap buildCurrent(const ActiveSession &session, const QHash<int, Media> &library);
    void scheduleRefresh();
    void loadLibraryIfNeeded(const QList<ActiveSession> &active);

    ActiveSessionRegistry &registry_;
    IMediaReader &media_;
    std::function<void(const QString &)> warning_;
    QString preferredTitleKey_;
    std::function<QString(int)> coverSource_;
    std::function<QString(const QString &)> pluginNames_;
    QVariantList sessions_;
    QString selectedKey_;
    QVariantMap current_;
    // Reading the whole library costs ~0.35 s on the GUI thread: it is cached and reread only when a
    // session needs a media not looked up since the last read, or after InvalidateLibrary().
    QHash<int, Media> library_;
    QSet<int> lookedUpIds_;
    bool libraryLoaded_ = false;
    bool refreshScheduled_ = false;
    bool readFailureWarned_ = false;
    QSet<int> requestedCovers_;
    QSet<int> missingCoverMetadataWarned_;
    QSet<int> coverLoadFailureWarned_;
};

#endif // HAIKENANIME_NOWWATCHINGCONTROLLER_H
