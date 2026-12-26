#ifndef HAIKENANIME_RECOGNITIONLISTMODEL_H
#define HAIKENANIME_RECOGNITIONLISTMODEL_H

#include <QAbstractListModel>
#include <QHash>
#include <QList>
#include <QSet>

#include <functional>

#include "../../domain/recognition/RecognitionRecord.h"

/// Recognition history rows for QML. Titles of library media are resolved by the controller.
class RecognitionListModel final : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        RecordIdRole = Qt::UserRole + 1,
        TitleRole,
        MediaIdRole,
        SeasonRole,
        EpisodeRole,
        StatusRole,
        PluginRole,
        PluginNameRole,
        UserRole,
        DeviceRole,
        DiagnosticRole,
        SyncStateRole,
        SyncErrorRole,
        UpdatedAtRole,
        CorrectableRole,
        CorrectedRole,
        SpecialLabelRole,
        SingleEpisodeRole
    };

    explicit RecognitionListModel(QObject *parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex &parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    /// singleEpisodeMediaIds holds the anime with one episode, whose rows do not show an episode number.
    void SetRecords(const QList<RecognitionRecord> &records, const QHash<int, QString> &mediaTitles,
                    const QSet<int> &singleEpisodeMediaIds);
    void AppendRecords(const QList<RecognitionRecord> &records, const QHash<int, QString> &mediaTitles,
                       const QSet<int> &singleEpisodeMediaIds);
    /// Name shown for a plugin id; ids are shown as they are until this is set.
    void SetPluginNames(std::function<QString(const QString &pluginId)> names);
    [[nodiscard]] const QList<RecognitionRecord> &records() const { return records_; }

private:
    QList<RecognitionRecord> records_;
    QHash<int, QString> mediaTitles_;
    QSet<int> singleEpisodeMediaIds_;
    std::function<QString(const QString &)> pluginNames_;
};

#endif // HAIKENANIME_RECOGNITIONLISTMODEL_H
