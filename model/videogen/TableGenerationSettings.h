#ifndef TABLEGENERATIONSETTINGS_H
#define TABLEGENERATIONSETTINGS_H

#include <QAbstractTableModel>
#include <QMap>
#include <QSet>
#include <QStringList>
#include <QVariantMap>

// Editable table of every registered video backend's settings: rows are
// built from AbstractVideoGenerator::availableSettings() of each backend,
// so implementing a new backend (with different settings) automatically
// adds its rows here — nothing else to write.
//
// Also persists multi-backend routing preferences in the SAME working-directory
// file (video_generation_settings.json):
//   - RoutingMode: SequentialFailover (use highest-priority/weight backend first,
//     then switch on quota limit) vs WeightedSplit (distribute across backends by
//     ponderated weights, e.g. 80 & 80 -> 50% / 50%, still switching on limit).
//   - Per-generator usage weights for every registered AbstractVideoGenerator.
class TableGenerationSettings : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum class RoutingMode
    {
        SequentialFailover,
        WeightedSplit
    };

    static const int IND_GENERATOR;
    static const int IND_SETTING;
    static const int IND_VALUE;

    explicit TableGenerationSettings(const QString &workingDirectory,
                                     QObject *parent = nullptr);

    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value,
                 int role = Qt::EditRole) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

    // Current values (defaults overlaid with saved edits) for one backend,
    // keyed by setting key — what AbstractVideoGenerator::generate() takes.
    QVariantMap settingsFor(const QString &generatorId) const;

    // --- Multi-generator routing & ponderated percentage weights ---
    RoutingMode routingMode() const { return m_routingMode; }
    void setRoutingMode(RoutingMode mode);
    static QString routingModeToString(RoutingMode mode);
    static RoutingMode routingModeFromString(const QString &str);

    // Registered video generator IDs ordered by (defaultPriority ASC, id ASC).
    QStringList registeredGeneratorIds() const;

    // Raw configured weight for one generator (>= 0; 0 disables it in routing).
    int usageWeight(const QString &generatorId) const;
    void setUsageWeight(const QString &generatorId, int weight);

    // Ponderated effective shares (0..100, summing to 100 across active
    // non-excluded generators). Example: weights 80 and 80 -> 50.0 and 50.0.
    // If all non-excluded generators have weight 0, falls back to equal shares
    // across all non-excluded generators so routing never deadlocks.
    QMap<QString, double> effectivePercentages(const QSet<QString> &excludedIds = {},
                                               const QStringList &restrictToIds = {}) const;

    // Human-readable one-line summary for UI dropdowns and progress logs.
    QString routingSummary() const;

signals:
    void routingChanged();

private:
    struct Row
    {
        QString generatorId;
        QString generatorName;
        QString key;
        QString label;
        QVariant defaultValue;
        QVariant value;
    };

    static const QStringList HEADER;

    QString m_filePath;
    QList<Row> m_rows;
    RoutingMode m_routingMode = RoutingMode::SequentialFailover;
    QMap<QString, int> m_usageWeights;

    void _loadFromFile();
    void _saveInFile();
};

#endif // TABLEGENERATIONSETTINGS_H
