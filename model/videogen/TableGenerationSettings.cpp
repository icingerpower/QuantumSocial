#include <algorithm>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include "AbstractVideoGenerator.h"

#include "TableGenerationSettings.h"

const QStringList TableGenerationSettings::HEADER{"Generator", "Setting", "Value"};
const int TableGenerationSettings::IND_GENERATOR{0};
const int TableGenerationSettings::IND_SETTING{1};
const int TableGenerationSettings::IND_VALUE{2};

namespace
{
const QString ROUTING_KEY = QStringLiteral("_routing");
const QString ROUTING_MODE_KEY = QStringLiteral("mode");
const QString ROUTING_WEIGHTS_KEY = QStringLiteral("weights");
} // namespace

TableGenerationSettings::TableGenerationSettings(const QString &workingDirectory,
                                                 QObject *parent)
    : QAbstractTableModel(parent)
{
    m_filePath = QDir{workingDirectory}.absoluteFilePath(
        QStringLiteral("video_generation_settings.json"));

    const auto &generators = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    for (const QString &genId : registeredGeneratorIds())
    {
        AbstractVideoGenerator *gen = generators.value(genId);
        if (!gen)
        {
            continue;
        }
        m_usageWeights.insert(genId, qMax(0, gen->defaultUsageWeight()));
        for (const auto &spec : gen->availableSettings())
        {
            Row row;
            row.generatorId = genId;
            row.generatorName = gen->getName();
            row.key = spec.key;
            row.label = spec.label;
            row.defaultValue = spec.defaultValue;
            row.value = spec.defaultValue;
            m_rows << row;
        }
    }
    _loadFromFile();
}

QVariant TableGenerationSettings::headerData(int section, Qt::Orientation orientation,
                                             int role) const
{
    if (role == Qt::DisplayRole && orientation == Qt::Horizontal)
    {
        return HEADER[section];
    }
    return QVariant{};
}

int TableGenerationSettings::rowCount(const QModelIndex &parent) const
{
    Q_UNUSED(parent);
    return m_rows.size();
}

int TableGenerationSettings::columnCount(const QModelIndex &parent) const
{
    Q_UNUSED(parent);
    return HEADER.size();
}

QVariant TableGenerationSettings::data(const QModelIndex &index, int role) const
{
    if (role != Qt::DisplayRole && role != Qt::EditRole)
    {
        return QVariant{};
    }
    const Row &row = m_rows[index.row()];
    switch (index.column())
    {
    case 0: // IND_GENERATOR
        return row.generatorName;
    case 1: // IND_SETTING
        return row.label;
    case 2: // IND_VALUE
        return row.value;
    default:
        return QVariant{};
    }
}

bool TableGenerationSettings::setData(const QModelIndex &index, const QVariant &value,
                                      int role)
{
    if (role != Qt::EditRole || index.column() != IND_VALUE)
    {
        return false;
    }
    Row &row = m_rows[index.row()];
    // The default's type defines the setting's type: an int setting stays an
    // int whatever the delegate hands back.
    QVariant converted = value;
    if (!converted.convert(row.defaultValue.metaType()))
    {
        return false;
    }
    row.value = converted;
    _saveInFile();
    emit dataChanged(index, index, {role, Qt::DisplayRole});
    return true;
}

Qt::ItemFlags TableGenerationSettings::flags(const QModelIndex &index) const
{
    Qt::ItemFlags itemFlags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (index.column() == IND_VALUE)
    {
        itemFlags |= Qt::ItemIsEditable;
    }
    return itemFlags;
}

QVariantMap TableGenerationSettings::settingsFor(const QString &generatorId) const
{
    QVariantMap settings;
    for (const Row &row : m_rows)
    {
        if (row.generatorId == generatorId)
        {
            settings.insert(row.key, row.value);
        }
    }
    return settings;
}

void TableGenerationSettings::setRoutingMode(RoutingMode mode)
{
    if (m_routingMode == mode)
    {
        return;
    }
    m_routingMode = mode;
    _saveInFile();
    emit routingChanged();
}

QString TableGenerationSettings::routingModeToString(RoutingMode mode)
{
    return mode == RoutingMode::WeightedSplit
        ? QStringLiteral("weighted")
        : QStringLiteral("failover");
}

TableGenerationSettings::RoutingMode TableGenerationSettings::routingModeFromString(
    const QString &str)
{
    const QString low = str.trimmed().toLower();
    if (low == QLatin1String("weighted") || low == QLatin1String("weighted_split")
        || low == QLatin1String("split"))
    {
        return RoutingMode::WeightedSplit;
    }
    return RoutingMode::SequentialFailover;
}

QStringList TableGenerationSettings::registeredGeneratorIds() const
{
    const auto &generators = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    QStringList ids = generators.keys();
    std::sort(ids.begin(), ids.end(), [&generators](const QString &a, const QString &b) {
        const auto *ga = generators.value(a);
        const auto *gb = generators.value(b);
        const int pa = ga ? ga->defaultPriority() : 100;
        const int pb = gb ? gb->defaultPriority() : 100;
        if (pa != pb)
        {
            return pa < pb;
        }
        return a < b;
    });
    return ids;
}

int TableGenerationSettings::usageWeight(const QString &generatorId) const
{
    if (m_usageWeights.contains(generatorId))
    {
        return qMax(0, m_usageWeights.value(generatorId));
    }
    if (auto *gen = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(generatorId))
    {
        return qMax(0, gen->defaultUsageWeight());
    }
    return 0;
}

void TableGenerationSettings::setUsageWeight(const QString &generatorId, int weight)
{
    if (generatorId.isEmpty())
    {
        return;
    }
    const int clamped = qBound(0, weight, 10000);
    if (m_usageWeights.contains(generatorId) && m_usageWeights.value(generatorId) == clamped)
    {
        return;
    }
    m_usageWeights.insert(generatorId, clamped);
    _saveInFile();
    emit routingChanged();
}

QMap<QString, double> TableGenerationSettings::effectivePercentages(
    const QSet<QString> &excludedIds,
    const QStringList &restrictToIds) const
{
    const auto &generators = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    const QStringList pool = restrictToIds.isEmpty() ? registeredGeneratorIds() : restrictToIds;

    QStringList validIds;
    double totalPositive = 0.0;
    for (const QString &id : pool)
    {
        if (excludedIds.contains(id) || !generators.contains(id))
        {
            continue;
        }
        validIds << id;
        const int w = usageWeight(id);
        if (w > 0)
        {
            totalPositive += static_cast<double>(w);
        }
    }

    QMap<QString, double> shares;
    if (validIds.isEmpty())
    {
        return shares;
    }

    if (totalPositive > 0.0)
    {
        for (const QString &id : validIds)
        {
            const int w = usageWeight(id);
            shares.insert(id, w > 0 ? (100.0 * static_cast<double>(w) / totalPositive) : 0.0);
        }
    }
    else
    {
        // All active weights are 0 -> gracefully distribute equally so routing never deadlocks.
        const double equalShare = 100.0 / static_cast<double>(validIds.size());
        for (const QString &id : validIds)
        {
            shares.insert(id, equalShare);
        }
    }
    return shares;
}

QString TableGenerationSettings::routingSummary() const
{
    const auto &generators = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    const QStringList ids = registeredGeneratorIds();
    const QMap<QString, double> shares = effectivePercentages();

    QStringList activeIds;
    for (const QString &id : ids)
    {
        if (shares.value(id, 0.0) > 0.0)
        {
            activeIds << id;
        }
    }
    if (activeIds.isEmpty())
    {
        return tr("No video generator available");
    }

    // Order active IDs by (weight DESC, priority ASC, id ASC) for display
    std::sort(activeIds.begin(), activeIds.end(), [this, &generators](const QString &a, const QString &b) {
        const int wa = usageWeight(a);
        const int wb = usageWeight(b);
        if (wa != wb)
        {
            return wa > wb;
        }
        const int pa = generators.value(a) ? generators.value(a)->defaultPriority() : 100;
        const int pb = generators.value(b) ? generators.value(b)->defaultPriority() : 100;
        if (pa != pb)
        {
            return pa < pb;
        }
        return a < b;
    });

    auto shortName = [&generators](const QString &id) {
        QString name = generators.value(id) ? generators.value(id)->getName() : id;
        name.remove(QStringLiteral(" (browser)"));
        return name.trimmed();
    };

    if (activeIds.size() == 1)
    {
        return tr("%1 only").arg(shortName(activeIds.first()));
    }

    if (m_routingMode == RoutingMode::SequentialFailover)
    {
        QStringList names;
        for (const QString &id : activeIds)
        {
            names << shortName(id);
        }
        return tr("%1 (switch on limit)").arg(names.join(QStringLiteral(" → ")));
    }

    QStringList parts;
    for (const QString &id : activeIds)
    {
        parts << QStringLiteral("%1% %2")
                     .arg(qRound(shares.value(id, 0.0)))
                     .arg(shortName(id));
    }
    return tr("%1 (+ failover)").arg(parts.join(QStringLiteral(" / ")));
}

void TableGenerationSettings::_loadFromFile()
{
    QFile file{m_filePath};
    if (!file.open(QFile::ReadOnly))
    {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();

    if (root.contains(ROUTING_KEY) && root.value(ROUTING_KEY).isObject())
    {
        const QJsonObject routingObj = root.value(ROUTING_KEY).toObject();
        if (routingObj.contains(ROUTING_MODE_KEY))
        {
            m_routingMode = routingModeFromString(
                routingObj.value(ROUTING_MODE_KEY).toString());
        }
        const QJsonObject weightsObj = routingObj.value(ROUTING_WEIGHTS_KEY).toObject();
        for (auto it = weightsObj.constBegin(); it != weightsObj.constEnd(); ++it)
        {
            if (it.value().isDouble())
            {
                m_usageWeights.insert(it.key(), qBound(0, it.value().toInt(), 10000));
            }
        }
    }

    for (Row &row : m_rows)
    {
        const QJsonObject generatorObj = root.value(row.generatorId).toObject();
        if (!generatorObj.contains(row.key))
        {
            continue;
        }
        QVariant saved = generatorObj.value(row.key).toVariant();
        if (saved.convert(row.defaultValue.metaType()))
        {
            row.value = saved;
        }
    }
}

void TableGenerationSettings::_saveInFile()
{
    QJsonObject root;

    QJsonObject weightsObj;
    for (auto it = m_usageWeights.cbegin(); it != m_usageWeights.cend(); ++it)
    {
        weightsObj.insert(it.key(), it.value());
    }
    QJsonObject routingObj;
    routingObj.insert(ROUTING_MODE_KEY, routingModeToString(m_routingMode));
    routingObj.insert(ROUTING_WEIGHTS_KEY, weightsObj);
    root.insert(ROUTING_KEY, routingObj);

    for (const Row &row : m_rows)
    {
        QJsonObject generatorObj = root.value(row.generatorId).toObject();
        generatorObj.insert(row.key, QJsonValue::fromVariant(row.value));
        root.insert(row.generatorId, generatorObj);
    }
    const QByteArray bytes = QJsonDocument{root}.toJson(QJsonDocument::Indented);
    QSaveFile file{m_filePath};
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
    {
        file.cancelWriting();
        return;
    }
    file.commit();
}
