#include <algorithm>
#include <cmath>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include "TableVideos.h"

namespace {

// Crockford base32: unambiguous alphabet (no I, L, O, U), so a code read
// back from a video caption or a burned-in watermark is hard to mistype.
const QString CROCKFORD = QStringLiteral("0123456789ABCDEFGHJKMNPQRSTVWXYZ");
const QString SHORTCODE_PREFIX = QStringLiteral("QS-");

QString encodeShortCode(qint64 number)
{
    QString digits;
    do
    {
        digits.prepend(CROCKFORD[number % 32]);
        number /= 32;
    } while (number > 0);
    while (digits.size() < 4)
    {
        digits.prepend(QLatin1Char('0'));
    }
    return SHORTCODE_PREFIX + digits;
}

// "#qs0001", "qs-0001" and "QS-0001" all normalize to "0001".
QString normalizeShortCode(const QString &code)
{
    QString normalized;
    for (const QChar &character : code)
    {
        if (character.isLetterOrNumber())
        {
            normalized += character.toUpper();
        }
    }
    if (normalized.startsWith(QLatin1String("QS")))
    {
        normalized = normalized.mid(2);
    }
    while (normalized.size() > 1 && normalized.startsWith(QLatin1Char('0')))
    {
        normalized = normalized.mid(1);
    }
    return normalized;
}

QJsonArray uuidsToJson(const QList<QUuid> &ids)
{
    QJsonArray array;
    for (const QUuid &id : ids)
    {
        array << id.toString(QUuid::WithoutBraces);
    }
    return array;
}

QJsonArray uuidsToJson(const QSet<QUuid> &ids)
{
    QList<QUuid> sorted{ids.begin(), ids.end()};
    std::sort(sorted.begin(), sorted.end());
    return uuidsToJson(sorted);
}

QList<QUuid> uuidsFromJson(const QJsonArray &array)
{
    QList<QUuid> ids;
    for (const QJsonValue &value : array)
    {
        const QUuid id = QUuid::fromString(value.toString());
        if (!id.isNull())
        {
            ids << id;
        }
    }
    return ids;
}

QJsonObject statsToJson(const AbstractSocialAccount::VideoStatistics &stats)
{
    QJsonObject obj{
        {QStringLiteral("views"), stats.views},
        {QStringLiteral("likes"), stats.likes},
        {QStringLiteral("comments"), stats.comments},
        {QStringLiteral("shares"), stats.shares},
        {QStringLiteral("impressions"), stats.impressions},
        {QStringLiteral("watchTimeSeconds"), stats.watchTimeSeconds},
        {QStringLiteral("avgWatchPercent"), stats.avgWatchPercent},
        {QStringLiteral("follows"), stats.followsFromVideo},
    };
    if (stats.saves >= 0)
    {
        obj.insert(QStringLiteral("saves"), stats.saves);
    }
    if (stats.avgWatchSeconds >= 0.0)
    {
        obj.insert(QStringLiteral("avgWatchSeconds"), stats.avgWatchSeconds);
    }
    if (stats.uniqueViewers >= 0)
    {
        obj.insert(QStringLiteral("uniqueViewers"), stats.uniqueViewers);
    }
    if (stats.femalePercent >= 0.0)
    {
        obj.insert(QStringLiteral("femalePercent"), stats.femalePercent);
    }
    if (stats.malePercent >= 0.0)
    {
        obj.insert(QStringLiteral("malePercent"), stats.malePercent);
    }
    if (stats.newViewerPercent >= 0.0)
    {
        obj.insert(QStringLiteral("newViewerPercent"), stats.newViewerPercent);
    }
    if (stats.forYouPercent >= 0.0)
    {
        obj.insert(QStringLiteral("forYouPercent"), stats.forYouPercent);
    }
    if (stats.searchPercent >= 0.0)
    {
        obj.insert(QStringLiteral("searchPercent"), stats.searchPercent);
    }
    return obj;
}

AbstractSocialAccount::VideoStatistics statsFromJson(const QJsonObject &obj)
{
    AbstractSocialAccount::VideoStatistics stats;
    stats.views = static_cast<qint64>(obj.value(QStringLiteral("views")).toDouble(-1));
    stats.likes = static_cast<qint64>(obj.value(QStringLiteral("likes")).toDouble(-1));
    stats.comments = static_cast<qint64>(obj.value(QStringLiteral("comments")).toDouble(-1));
    stats.shares = static_cast<qint64>(obj.value(QStringLiteral("shares")).toDouble(-1));
    stats.saves = static_cast<qint64>(obj.value(QStringLiteral("saves")).toDouble(-1));
    stats.impressions = static_cast<qint64>(obj.value(QStringLiteral("impressions")).toDouble(-1));
    stats.watchTimeSeconds
        = static_cast<qint64>(obj.value(QStringLiteral("watchTimeSeconds")).toDouble(-1));
    stats.avgWatchSeconds = obj.value(QStringLiteral("avgWatchSeconds")).toDouble(-1.0);
    stats.avgWatchPercent = obj.value(QStringLiteral("avgWatchPercent")).toDouble(-1.0);
    stats.followsFromVideo = static_cast<qint64>(obj.value(QStringLiteral("follows")).toDouble(-1));
    stats.uniqueViewers = static_cast<qint64>(obj.value(QStringLiteral("uniqueViewers")).toDouble(-1));
    stats.femalePercent = obj.value(QStringLiteral("femalePercent")).toDouble(-1.0);
    stats.malePercent = obj.value(QStringLiteral("malePercent")).toDouble(-1.0);
    stats.newViewerPercent = obj.value(QStringLiteral("newViewerPercent")).toDouble(-1.0);
    stats.forYouPercent = obj.value(QStringLiteral("forYouPercent")).toDouble(-1.0);
    stats.searchPercent = obj.value(QStringLiteral("searchPercent")).toDouble(-1.0);
    return stats;
}

// The age at which videos are compared: raw counts on these platforms have
// mostly plateaued by then, so sparse/late fetching barely hurts accuracy.
constexpr double CANONICAL_AGE_HOURS = 7.0 * 24.0;

struct PublicationMetric
{
    double views = -1.0;
    double engagement = -1.0;
};

qint64 effectiveViewsOf(const AbstractSocialAccount::VideoStatistics &stats)
{
    return stats.views >= 0 ? stats.views : stats.impressions;
}

AbstractSocialAccount::VideoStatistics latestEffectiveStats(
    const TableVideos::Publication &publication)
{
    AbstractSocialAccount::VideoStatistics merged;
    QDateTime bestViewsDate;
    QDateTime bestLikesDate;
    QDateTime bestCommentsDate;
    QDateTime bestSharesDate;
    QDateTime bestSavesDate;
    QDateTime bestImpressionsDate;
    QDateTime bestWatchTimeDate;
    QDateTime bestAvgWatchSecDate;
    QDateTime bestAvgWatchPctDate;
    QDateTime bestFollowsDate;
    QDateTime bestUniqueViewersDate;
    QDateTime bestFemaleDate;
    QDateTime bestMaleDate;
    QDateTime bestNewViewerDate;
    QDateTime bestForYouDate;
    QDateTime bestSearchDate;

    for (const TableVideos::StatSnapshot &snapshot : publication.snapshots)
    {
        const qint64 v = effectiveViewsOf(snapshot.stats);
        if (v >= 0 && (!bestViewsDate.isValid() || snapshot.fetchDate >= bestViewsDate))
        {
            merged.views = v;
            bestViewsDate = snapshot.fetchDate;
        }
        if (snapshot.stats.likes >= 0
            && (!bestLikesDate.isValid() || snapshot.fetchDate >= bestLikesDate))
        {
            merged.likes = snapshot.stats.likes;
            bestLikesDate = snapshot.fetchDate;
        }
        if (snapshot.stats.comments >= 0
            && (!bestCommentsDate.isValid() || snapshot.fetchDate >= bestCommentsDate))
        {
            merged.comments = snapshot.stats.comments;
            bestCommentsDate = snapshot.fetchDate;
        }
        if (snapshot.stats.shares >= 0
            && (!bestSharesDate.isValid() || snapshot.fetchDate >= bestSharesDate))
        {
            merged.shares = snapshot.stats.shares;
            bestSharesDate = snapshot.fetchDate;
        }
        if (snapshot.stats.saves >= 0
            && (!bestSavesDate.isValid() || snapshot.fetchDate >= bestSavesDate))
        {
            merged.saves = snapshot.stats.saves;
            bestSavesDate = snapshot.fetchDate;
        }
        if (snapshot.stats.impressions >= 0
            && (!bestImpressionsDate.isValid() || snapshot.fetchDate >= bestImpressionsDate))
        {
            merged.impressions = snapshot.stats.impressions;
            bestImpressionsDate = snapshot.fetchDate;
        }
        if (snapshot.stats.watchTimeSeconds >= 0
            && (!bestWatchTimeDate.isValid() || snapshot.fetchDate >= bestWatchTimeDate))
        {
            merged.watchTimeSeconds = snapshot.stats.watchTimeSeconds;
            bestWatchTimeDate = snapshot.fetchDate;
        }
        if (snapshot.stats.avgWatchSeconds >= 0.0
            && (!bestAvgWatchSecDate.isValid() || snapshot.fetchDate >= bestAvgWatchSecDate))
        {
            merged.avgWatchSeconds = snapshot.stats.avgWatchSeconds;
            bestAvgWatchSecDate = snapshot.fetchDate;
        }
        if (snapshot.stats.avgWatchPercent >= 0.0
            && (!bestAvgWatchPctDate.isValid() || snapshot.fetchDate >= bestAvgWatchPctDate))
        {
            merged.avgWatchPercent = snapshot.stats.avgWatchPercent;
            bestAvgWatchPctDate = snapshot.fetchDate;
        }
        if (snapshot.stats.followsFromVideo >= 0
            && (!bestFollowsDate.isValid() || snapshot.fetchDate >= bestFollowsDate))
        {
            merged.followsFromVideo = snapshot.stats.followsFromVideo;
            bestFollowsDate = snapshot.fetchDate;
        }
        if (snapshot.stats.uniqueViewers >= 0
            && (!bestUniqueViewersDate.isValid() || snapshot.fetchDate >= bestUniqueViewersDate))
        {
            merged.uniqueViewers = snapshot.stats.uniqueViewers;
            bestUniqueViewersDate = snapshot.fetchDate;
        }
        if (snapshot.stats.femalePercent >= 0.0
            && (!bestFemaleDate.isValid() || snapshot.fetchDate >= bestFemaleDate))
        {
            merged.femalePercent = snapshot.stats.femalePercent;
            bestFemaleDate = snapshot.fetchDate;
        }
        if (snapshot.stats.malePercent >= 0.0
            && (!bestMaleDate.isValid() || snapshot.fetchDate >= bestMaleDate))
        {
            merged.malePercent = snapshot.stats.malePercent;
            bestMaleDate = snapshot.fetchDate;
        }
        if (snapshot.stats.newViewerPercent >= 0.0
            && (!bestNewViewerDate.isValid() || snapshot.fetchDate >= bestNewViewerDate))
        {
            merged.newViewerPercent = snapshot.stats.newViewerPercent;
            bestNewViewerDate = snapshot.fetchDate;
        }
        if (snapshot.stats.forYouPercent >= 0.0
            && (!bestForYouDate.isValid() || snapshot.fetchDate >= bestForYouDate))
        {
            merged.forYouPercent = snapshot.stats.forYouPercent;
            bestForYouDate = snapshot.fetchDate;
        }
        if (snapshot.stats.searchPercent >= 0.0
            && (!bestSearchDate.isValid() || snapshot.fetchDate >= bestSearchDate))
        {
            merged.searchPercent = snapshot.stats.searchPercent;
            bestSearchDate = snapshot.fetchDate;
        }
    }
    return merged;
}

// Estimates the view count and engagement of one publication: log-time
// interpolation at the canonical age when snapshots bracket it, else the
// nearest/latest snapshot immediately so freshly retrieved statistics show
// up without waiting several days.
bool metricAtCanonicalAge(const TableVideos::Publication &publication,
                          PublicationMetric &metric)
{
    if (publication.snapshots.isEmpty())
    {
        return false;
    }

    const AbstractSocialAccount::VideoStatistics mergedLatest = latestEffectiveStats(publication);

    if (publication.publishDate.isValid())
    {
        for (const auto wantedSource : {AbstractSocialAccount::StatSource::PublicView,
                                        AbstractSocialAccount::StatSource::Analytics})
        {
            struct Point
            {
                double ageHours;
                const TableVideos::StatSnapshot *snapshot;
            };
            QList<Point> points;
            for (const auto &snapshot : publication.snapshots)
            {
                const qint64 v = effectiveViewsOf(snapshot.stats);
                if (snapshot.source != wantedSource || v < 0)
                {
                    continue;
                }
                const double ageHours = std::max(
                    0.0, publication.publishDate.msecsTo(snapshot.fetchDate) / 3'600'000.0);
                points << Point{ageHours, &snapshot};
            }
            if (points.isEmpty())
            {
                continue;
            }
            std::sort(points.begin(), points.end(),
                      [](const Point &a, const Point &b) { return a.ageHours < b.ageHours; });

            const Point *before = nullptr;
            const Point *after = nullptr;
            const Point *nearest = &points.last();
            for (const Point &point : points)
            {
                if (point.ageHours > 0.0 && point.ageHours <= CANONICAL_AGE_HOURS)
                {
                    before = &point;
                }
                else if (point.ageHours > CANONICAL_AGE_HOURS && !after)
                {
                    after = &point;
                }
                if (std::abs(point.ageHours - CANONICAL_AGE_HOURS)
                    <= std::abs(nearest->ageHours - CANONICAL_AGE_HOURS))
                {
                    nearest = &point;
                }
            }

            if (before && after)
            {
                const double logT = std::log(CANONICAL_AGE_HOURS);
                const double logBefore = std::log(before->ageHours);
                const double logAfter = std::log(after->ageHours);
                const double fraction = logAfter > logBefore
                    ? (logT - logBefore) / (logAfter - logBefore)
                    : 0.0;
                const double vBefore = static_cast<double>(effectiveViewsOf(before->snapshot->stats));
                const double vAfter = static_cast<double>(effectiveViewsOf(after->snapshot->stats));
                metric.views = vBefore + fraction * (vAfter - vBefore);
            }
            else
            {
                metric.views = static_cast<double>(effectiveViewsOf(nearest->snapshot->stats));
            }

            const auto &stats = nearest->snapshot->stats;
            const qint64 likes = stats.likes >= 0 ? stats.likes : mergedLatest.likes;
            const qint64 comments = stats.comments >= 0 ? stats.comments : mergedLatest.comments;
            const qint64 shares = stats.shares >= 0 ? stats.shares : mergedLatest.shares;
            const qint64 saves = stats.saves >= 0 ? stats.saves : mergedLatest.saves;
            if (metric.views > 0.0 && (likes >= 0 || comments >= 0 || shares >= 0 || saves >= 0))
            {
                const double interactions = std::max<qint64>(likes, 0)
                    + std::max<qint64>(comments, 0)
                    + std::max<qint64>(shares, 0)
                    + std::max<qint64>(saves, 0);
                metric.engagement = interactions / metric.views;
            }
            return true;
        }
    }

    if (mergedLatest.views >= 0)
    {
        metric.views = static_cast<double>(mergedLatest.views);
        if (metric.views > 0.0
            && (mergedLatest.likes >= 0 || mergedLatest.comments >= 0
                || mergedLatest.shares >= 0 || mergedLatest.saves >= 0))
        {
            const double interactions = std::max<qint64>(mergedLatest.likes, 0)
                + std::max<qint64>(mergedLatest.comments, 0)
                + std::max<qint64>(mergedLatest.shares, 0)
                + std::max<qint64>(mergedLatest.saves, 0);
            metric.engagement = interactions / metric.views;
        }
        return true;
    }
    return false;
}

// Median where each sample can count more or less than one video (derived
// videos contribute with half weight).
double weightedMedian(QList<QPair<double, double>> samples)
{
    if (samples.isEmpty())
    {
        return -1.0;
    }
    std::sort(samples.begin(), samples.end());
    double total = 0.0;
    for (const auto &sample : samples)
    {
        total += sample.second;
    }
    double cumulated = 0.0;
    for (const auto &sample : samples)
    {
        cumulated += sample.second;
        if (cumulated >= total / 2.0)
        {
            return sample.first;
        }
    }
    return samples.last().first;
}

} // namespace

const QStringList TableVideos::HEADER{
    "Code", "Created", "Derivation", "Values", "Publications", "Views", "Likes"};
const int TableVideos::IND_SHORTCODE{0};
const int TableVideos::IND_DATE{1};
const int TableVideos::IND_DERIVATION{2};
const int TableVideos::IND_VALUES{3};
const int TableVideos::IND_PUBLICATIONS{4};
const int TableVideos::IND_VIEWS{5};
const int TableVideos::IND_LIKES{6};

TableVideos::TableVideos(const QString &workingDirectory, QObject *parent)
    : QAbstractTableModel(parent)
{
    m_filePath = QDir{workingDirectory}.absoluteFilePath(QStringLiteral("videos.json"));
    _loadFromFile();
}

TableVideos::~TableVideos() = default;

void TableVideos::setValueNameResolver(std::function<QString(const QUuid &)> resolver)
{
    m_valueNameResolver = std::move(resolver);
    if (!m_videos.isEmpty())
    {
        emit dataChanged(index(0, IND_VALUES), index(m_videos.size() - 1, IND_VALUES));
    }
}

QVariant TableVideos::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role == Qt::DisplayRole && orientation == Qt::Horizontal)
    {
        return HEADER[section];
    }
    return QVariant{};
}

int TableVideos::rowCount(const QModelIndex &parent) const
{
    Q_UNUSED(parent);
    return m_videos.size();
}

int TableVideos::columnCount(const QModelIndex &parent) const
{
    Q_UNUSED(parent);
    return HEADER.size();
}

QVariant TableVideos::data(const QModelIndex &index, int role) const
{
    if (role != Qt::DisplayRole)
    {
        return QVariant{};
    }
    const VideoRecord &record = m_videos[index.row()];
    switch (index.column())
    {
    case 0: // IND_SHORTCODE (constant not usable in a case label)
        return record.shortCode;
    case 1: // IND_DATE
        return record.generatedDate.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm"));
    case 2: // IND_DERIVATION
        return record.derivation;
    case 3: // IND_VALUES
    {
        QStringList names;
        for (const QUuid &valueId : record.propertyValueIds)
        {
            const QString name = m_valueNameResolver ? m_valueNameResolver(valueId) : QString{};
            names << (name.isEmpty() ? valueId.toString(QUuid::WithoutBraces).left(8) : name);
        }
        return names.join(QStringLiteral(", "));
    }
    case 4: // IND_PUBLICATIONS
    {
        QStringList platforms;
        for (const Publication &publication : record.publications)
        {
            platforms << publication.platformId;
        }
        return platforms.join(QStringLiteral(", "));
    }
    case 5: // IND_VIEWS
    case 6: // IND_LIKES
    {
        // Sum of each publication's latest snapshot; blank until data exists.
        qint64 total = -1;
        for (const Publication &publication : record.publications)
        {
            if (publication.snapshots.isEmpty())
            {
                continue;
            }
            const auto merged = latestEffectiveStats(publication);
            const qint64 value = index.column() == 5 ? merged.views : merged.likes;
            if (value >= 0)
            {
                total = std::max<qint64>(total, 0) + value;
            }
        }
        return total >= 0 ? QVariant{total} : QVariant{};
    }
    default:
        return QVariant{};
    }
}

QUuid TableVideos::addVideo(const QList<QUuid> &propertyValueIds,
                            const QList<QUuid> &sourceVideoIds,
                            const QString &derivation,
                            const QUuid &projectId)
{
    VideoRecord record;
    record.id = QUuid::createUuid();
    record.projectId = projectId;
    record.shortCode = encodeShortCode(m_nextShortCode++);
    record.generatedDate = QDateTime::currentDateTimeUtc();
    record.derivation = derivation;
    record.sourceVideoIds = sourceVideoIds;
    record.propertyValueIds = propertyValueIds;

    // Derived videos inherit their sources' recipe: the union is stored
    // explicitly so it stays true even if the source records change later.
    for (const QUuid &sourceId : sourceVideoIds)
    {
        if (const VideoRecord *source = recordFromId(sourceId))
        {
            for (const QUuid &valueId : source->propertyValueIds)
            {
                if (!record.propertyValueIds.contains(valueId))
                {
                    record.propertyValueIds << valueId;
                }
            }
        }
    }

    const int row = m_videos.size();
    beginInsertRows(QModelIndex{}, row, row);
    m_videos << record;
    endInsertRows();
    _saveInFile();
    return record.id;
}

const TableVideos::VideoRecord *TableVideos::recordAt(int row) const
{
    return row >= 0 && row < m_videos.size() ? &m_videos[row] : nullptr;
}

const TableVideos::VideoRecord *TableVideos::recordFromId(const QUuid &videoId) const
{
    return const_cast<TableVideos *>(this)->_recordFromId(videoId);
}

const TableVideos::VideoRecord *TableVideos::recordFromShortCode(const QString &shortCode) const
{
    const QString wanted = normalizeShortCode(shortCode);
    if (wanted.isEmpty())
    {
        return nullptr;
    }
    for (const VideoRecord &record : m_videos)
    {
        if (normalizeShortCode(record.shortCode) == wanted)
        {
            return &record;
        }
    }
    return nullptr;
}

const TableVideos::VideoRecord *TableVideos::recordFromPostUrl(const QString &postUrl) const
{
    const QString trimmed = postUrl.trimmed();
    if (trimmed.isEmpty())
    {
        return nullptr;
    }
    for (const VideoRecord &record : m_videos)
    {
        for (const Publication &publication : record.publications)
        {
            if (publication.postUrl.trimmed() == trimmed)
            {
                return &record;
            }
        }
    }
    return nullptr;
}

QList<const TableVideos::VideoRecord *> TableVideos::recordsForProject(
    const QUuid &projectId) const
{
    QList<const VideoRecord *> records;
    for (const VideoRecord &record : m_videos)
    {
        if (record.projectId == projectId)
        {
            records << &record;
        }
    }
    std::sort(records.begin(), records.end(),
              [](const VideoRecord *a, const VideoRecord *b) {
        return a->generatedDate > b->generatedDate;
    });
    return records;
}

int TableVideos::rowOfId(const QUuid &videoId) const
{
    for (int row = 0; row < m_videos.size(); ++row)
    {
        if (m_videos[row].id == videoId)
        {
            return row;
        }
    }
    return -1;
}

bool TableVideos::isPublished(const QUuid &videoId) const
{
    const VideoRecord *record = recordFromId(videoId);
    return record && (record->published || !record->publications.isEmpty());
}

void TableVideos::setPublished(const QUuid &videoId, bool published)
{
    VideoRecord *record = _recordFromId(videoId);
    if (!record)
    {
        return;
    }
    record->published = published;
    if (!published)
    {
        record->publications.clear();
    }
    _saveInFile();
    _emitRowChanged(rowOfId(videoId));
}

void TableVideos::addPublication(const QUuid &videoId, const QString &platformId,
                                 const QString &postUrl, const QDateTime &publishDate,
                                 qint64 followersAtPublish)
{
    VideoRecord *record = _recordFromId(videoId);
    if (!record)
    {
        return;
    }
    const auto isConcretePostUrl = [](const QString &u) {
        return !u.contains(QLatin1Char('#'))
            && (u.contains(QLatin1String("/video/"), Qt::CaseInsensitive)
                || u.contains(QLatin1String("/photo/"), Qt::CaseInsensitive)
                || u.contains(QLatin1String("/pin/"), Qt::CaseInsensitive)
                || u.contains(QLatin1String("/shorts/"), Qt::CaseInsensitive)
                || u.contains(QLatin1String("/reel/"), Qt::CaseInsensitive)
                || u.contains(QLatin1String("watch?v="), Qt::CaseInsensitive));
    };
    record->published = true;
    for (Publication &existing : record->publications)
    {
        if (!postUrl.isEmpty() && existing.postUrl == postUrl)
        {
            if (existing.platformId.isEmpty() && !platformId.isEmpty())
            {
                existing.platformId = platformId;
            }
            if (!existing.publishDate.isValid() && publishDate.isValid())
            {
                existing.publishDate = publishDate;
            }
            if (existing.followersAtPublish <= 0 && followersAtPublish > 0)
            {
                existing.followersAtPublish = followersAtPublish;
            }
            _emitRowChanged(rowOfId(videoId));
            _saveInFile();
            return;
        }
        // Upgrade a profile-level placeholder URL (recorded at publish time before
        // the platform assigned a post ID) to the real discovered post URL in-place.
        if (existing.platformId == platformId
            && !isConcretePostUrl(existing.postUrl)
            && isConcretePostUrl(postUrl))
        {
            existing.postUrl = postUrl;
            existing.snapshots.clear();
            if (publishDate.isValid())
            {
                existing.publishDate = publishDate;
            }
            if (existing.followersAtPublish <= 0 && followersAtPublish > 0)
            {
                existing.followersAtPublish = followersAtPublish;
            }
            _emitRowChanged(rowOfId(videoId));
            _saveInFile();
            return;
        }
    }
    Publication publication;
    publication.platformId = platformId;
    publication.postUrl = postUrl;
    publication.publishDate = publishDate;
    publication.followersAtPublish = followersAtPublish;
    record->publications << publication;
    _emitRowChanged(rowOfId(videoId));
    _saveInFile();
}

void TableVideos::addSnapshot(const QUuid &videoId, const QString &postUrl,
                              AbstractSocialAccount::StatSource source,
                              const AbstractSocialAccount::VideoStatistics &stats)
{
    VideoRecord *record = _recordFromId(videoId);
    if (!record)
    {
        return;
    }
    for (Publication &publication : record->publications)
    {
        if (publication.postUrl != postUrl)
        {
            continue;
        }
        StatSnapshot snapshot;
        snapshot.fetchDate = QDateTime::currentDateTimeUtc();
        snapshot.source = source;
        snapshot.stats = stats;
        publication.snapshots << snapshot;

        // Having real data auto-ticks the plan view's "stats" checkboxes.
        for (const QUuid &valueId : record->propertyValueIds)
        {
            record->statsValueIds.insert(valueId);
        }
        _emitRowChanged(rowOfId(videoId));
        _saveInFile();
        return;
    }
}

void TableVideos::setValueChecked(const QUuid &videoId, const QUuid &valueId,
                                  ValueCheck which, bool checked)
{
    VideoRecord *record = _recordFromId(videoId);
    if (!record)
    {
        return;
    }
    QSet<QUuid> &ids = which == ValueCheck::Generated
        ? record->generatedValueIds
        : record->statsValueIds;
    if (checked == ids.contains(valueId))
    {
        return;
    }
    if (checked)
    {
        ids.insert(valueId);
    }
    else
    {
        ids.remove(valueId);
    }
    _emitRowChanged(rowOfId(videoId));
    _saveInFile();
}

bool TableVideos::isValueChecked(const QUuid &videoId, const QUuid &valueId,
                                 ValueCheck which) const
{
    const VideoRecord *record = recordFromId(videoId);
    if (!record)
    {
        return false;
    }
    return which == ValueCheck::Generated
        ? record->generatedValueIds.contains(valueId)
        : record->statsValueIds.contains(valueId);
}

QList<TableVideos::DuePublication> TableVideos::duePublications(const QDateTime &now) const
{
    QList<DuePublication> due;
    for (const VideoRecord &record : m_videos)
    {
        for (const Publication &publication : record.publications)
        {
            const QString &u = publication.postUrl;
            const bool isPostUrl = !u.isEmpty()
                && !u.contains(QLatin1Char('#'))
                && (u.contains(QLatin1String("/video/"), Qt::CaseInsensitive)
                    || u.contains(QLatin1String("/photo/"), Qt::CaseInsensitive)
                    || u.contains(QLatin1String("/pin/"), Qt::CaseInsensitive)
                    || u.contains(QLatin1String("/shorts/"), Qt::CaseInsensitive)
                    || u.contains(QLatin1String("/reel/"), Qt::CaseInsensitive)
                    || u.contains(QLatin1String("watch?v="), Qt::CaseInsensitive));
            if (!isPostUrl || !publication.publishDate.isValid())
            {
                continue;
            }
            const double ageHours = publication.publishDate.msecsTo(now) / 3'600'000.0;
            if (ageHours <= 0.0)
            {
                continue;
            }
            const double intervalHours = ageHours < 7 * 24 ? 24.0
                : ageHours < 60 * 24 ? 7.0 * 24.0
                : 30.0 * 24.0;

            QDateTime lastFetch;
            for (const StatSnapshot &snapshot : publication.snapshots)
            {
                if (!lastFetch.isValid() || snapshot.fetchDate > lastFetch)
                {
                    lastFetch = snapshot.fetchDate;
                }
            }
            if (!lastFetch.isValid()
                || lastFetch.msecsTo(now) / 3'600'000.0 >= intervalHours)
            {
                due << DuePublication{record.id, publication.platformId, publication.postUrl};
            }
        }
    }
    return due;
}

namespace {

struct AggregateSampleBuckets
{
    QList<QPair<double, double>> normViews;
    QList<QPair<double, double>> engagement;
    QList<QPair<double, double>> femalePct;
    QList<QPair<double, double>> malePct;
    QList<QPair<double, double>> avgWatchSec;
    QList<QPair<double, double>> fullWatchPct;
    QList<QPair<double, double>> forYouPct;
};

void accumulateRecordPublications(const TableVideos::VideoRecord &record,
                                  TableVideos::AggregateStats &aggregate,
                                  AggregateSampleBuckets &buckets)
{
    ++aggregate.videoCount;
    if (!aggregate.lastUsed.isValid() || record.generatedDate > aggregate.lastUsed)
    {
        aggregate.lastUsed = record.generatedDate;
    }

    const double weight
        = record.derivation == QLatin1String("original") || record.derivation.isEmpty()
        ? 1.0 : 0.5;
    for (const TableVideos::Publication &publication : record.publications)
    {
        if (publication.snapshots.isEmpty())
        {
            continue;
        }
        const AbstractSocialAccount::VideoStatistics latest = latestEffectiveStats(publication);
        if (latest.views >= 0)
        {
            aggregate.totalViews = std::max<qint64>(aggregate.totalViews, 0) + latest.views;
        }
        if (latest.likes >= 0)
        {
            aggregate.totalLikes = std::max<qint64>(aggregate.totalLikes, 0) + latest.likes;
        }
        if (latest.comments >= 0)
        {
            aggregate.totalComments
                = std::max<qint64>(aggregate.totalComments, 0) + latest.comments;
        }
        if (latest.shares >= 0 || latest.saves >= 0)
        {
            const qint64 combinedSharesSaves = std::max<qint64>(latest.shares, 0)
                + std::max<qint64>(latest.saves, 0);
            aggregate.totalShares
                = std::max<qint64>(aggregate.totalShares, 0) + combinedSharesSaves;
        }
        if (latest.followsFromVideo >= 0)
        {
            aggregate.totalFollows
                = std::max<qint64>(aggregate.totalFollows, 0) + latest.followsFromVideo;
        }
        if (latest.watchTimeSeconds >= 0)
        {
            aggregate.totalWatchTimeSeconds
                = std::max<qint64>(aggregate.totalWatchTimeSeconds, 0) + latest.watchTimeSeconds;
        }
        if (latest.femalePercent >= 0.0)
        {
            buckets.femalePct << qMakePair(latest.femalePercent, weight);
        }
        if (latest.malePercent >= 0.0)
        {
            buckets.malePct << qMakePair(latest.malePercent, weight);
        }
        if (latest.avgWatchSeconds >= 0.0)
        {
            buckets.avgWatchSec << qMakePair(latest.avgWatchSeconds, weight);
        }
        if (latest.avgWatchPercent >= 0.0)
        {
            buckets.fullWatchPct << qMakePair(latest.avgWatchPercent, weight);
        }
        if (latest.forYouPercent >= 0.0)
        {
            buckets.forYouPct << qMakePair(latest.forYouPercent, weight);
        }

        PublicationMetric metric;
        if (!metricAtCanonicalAge(publication, metric))
        {
            continue;
        }
        if (metric.views >= 0.0 && publication.followersAtPublish > 0)
        {
            buckets.normViews << qMakePair(
                metric.views / publication.followersAtPublish, weight);
        }
        if (metric.engagement >= 0.0)
        {
            buckets.engagement << qMakePair(metric.engagement, weight);
        }
    }
}

void finalizeAggregateMedians(TableVideos::AggregateStats &aggregate,
                              const AggregateSampleBuckets &buckets)
{
    aggregate.medianNormViews = weightedMedian(buckets.normViews);
    aggregate.medianEngagement = weightedMedian(buckets.engagement);
    aggregate.medianFemalePercent = weightedMedian(buckets.femalePct);
    aggregate.medianMalePercent = weightedMedian(buckets.malePct);
    aggregate.medianAvgWatchSeconds = weightedMedian(buckets.avgWatchSec);
    aggregate.medianFullWatchPercent = weightedMedian(buckets.fullWatchPct);
    aggregate.medianForYouPercent = weightedMedian(buckets.forYouPct);
}

} // namespace

TableVideos::AggregateStats TableVideos::aggregateForValue(const QUuid &valueId) const
{
    AggregateStats aggregate;
    AggregateSampleBuckets buckets;

    for (const VideoRecord &record : m_videos)
    {
        if (!record.propertyValueIds.contains(valueId))
        {
            continue;
        }
        accumulateRecordPublications(record, aggregate, buckets);
    }

    finalizeAggregateMedians(aggregate, buckets);
    return aggregate;
}

TableVideos::AggregateStats TableVideos::aggregateForRecord(const VideoRecord &record)
{
    AggregateStats aggregate;
    AggregateSampleBuckets buckets;
    accumulateRecordPublications(record, aggregate, buckets);
    finalizeAggregateMedians(aggregate, buckets);
    return aggregate;
}

AbstractSocialAccount::VideoStatistics TableVideos::mergedLatestStats(const Publication &publication)
{
    return latestEffectiveStats(publication);
}

TableVideos::AggregateStats TableVideos::aggregateForVideo(const QUuid &videoId) const
{
    const VideoRecord *record = recordFromId(videoId);
    return record ? aggregateForRecord(*record) : AggregateStats{};
}

bool TableVideos::hasRetrievedStatistics(const QUuid &videoId) const
{
    const VideoRecord *record = recordFromId(videoId);
    if (!record)
    {
        return false;
    }
    for (const Publication &publication : record->publications)
    {
        if (!publication.snapshots.isEmpty())
        {
            return true;
        }
    }
    return false;
}

bool TableVideos::removeVideo(const QUuid &videoId)
{
    if (hasRetrievedStatistics(videoId))
    {
        return false;
    }
    const int row = rowOfId(videoId);
    if (row < 0)
    {
        return false;
    }
    beginRemoveRows(QModelIndex{}, row, row);
    m_videos.removeAt(row);
    endRemoveRows();
    _saveInFile();
    return true;
}

TableVideos::VideoRecord *TableVideos::_recordFromId(const QUuid &videoId)
{
    for (VideoRecord &record : m_videos)
    {
        if (record.id == videoId)
        {
            return &record;
        }
    }
    return nullptr;
}

void TableVideos::_emitRowChanged(int row)
{
    if (row >= 0)
    {
        emit dataChanged(index(row, 0), index(row, HEADER.size() - 1));
    }
}

void TableVideos::_loadFromFile()
{
    auto readJsonObject = [](const QString &path, QJsonObject &outRoot) -> bool {
        QFile file{path};
        if (!file.open(QFile::ReadOnly))
        {
            return false;
        }
        const QByteArray raw = file.readAll();
        file.close();
        if (raw.trimmed().isEmpty())
        {
            return false;
        }
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject())
        {
            return false;
        }
        outRoot = doc.object();
        return true;
    };

    QJsonObject root;
    if (!readJsonObject(m_filePath, root))
    {
        const QString backupPath = m_filePath + QStringLiteral(".bak");
        if (!readJsonObject(backupPath, root))
        {
            return;
        }
    }

    m_nextShortCode = static_cast<qint64>(
        root.value(QStringLiteral("nextShortCode")).toDouble(1));
    for (const QJsonValue &videoValue : root.value(QStringLiteral("videos")).toArray())
    {
        const QJsonObject videoObj = videoValue.toObject();
        VideoRecord record;
        record.id = QUuid::fromString(videoObj.value(QStringLiteral("id")).toString());
        if (record.id.isNull())
        {
            continue;
        }
        record.projectId
            = QUuid::fromString(videoObj.value(QStringLiteral("projectId")).toString());
        record.shortCode = videoObj.value(QStringLiteral("shortCode")).toString();
        record.generatedDate = QDateTime::fromString(
            videoObj.value(QStringLiteral("generatedDate")).toString(), Qt::ISODate);
        record.derivation = videoObj.value(QStringLiteral("derivation")).toString();
        record.sourceVideoIds
            = uuidsFromJson(videoObj.value(QStringLiteral("sourceVideoIds")).toArray());
        record.propertyValueIds
            = uuidsFromJson(videoObj.value(QStringLiteral("propertyValueIds")).toArray());
        const auto generated
            = uuidsFromJson(videoObj.value(QStringLiteral("generatedValueIds")).toArray());
        record.generatedValueIds = QSet<QUuid>{generated.begin(), generated.end()};
        const auto fetched
            = uuidsFromJson(videoObj.value(QStringLiteral("statsValueIds")).toArray());
        record.statsValueIds = QSet<QUuid>{fetched.begin(), fetched.end()};
        record.published = videoObj.value(QStringLiteral("published")).toBool(false);

        for (const QJsonValue &pubValue : videoObj.value(QStringLiteral("publications")).toArray())
        {
            const QJsonObject pubObj = pubValue.toObject();
            Publication publication;
            publication.platformId = pubObj.value(QStringLiteral("platformId")).toString();
            publication.postUrl = pubObj.value(QStringLiteral("postUrl")).toString();
            publication.publishDate = QDateTime::fromString(
                pubObj.value(QStringLiteral("publishDate")).toString(), Qt::ISODate);
            publication.followersAtPublish = static_cast<qint64>(
                pubObj.value(QStringLiteral("followersAtPublish")).toDouble(-1));
            for (const QJsonValue &snapValue
                 : pubObj.value(QStringLiteral("snapshots")).toArray())
            {
                const QJsonObject snapObj = snapValue.toObject();
                StatSnapshot snapshot;
                snapshot.fetchDate = QDateTime::fromString(
                    snapObj.value(QStringLiteral("fetchDate")).toString(), Qt::ISODate);
                snapshot.source = AbstractSocialAccount::statSourceFromKey(
                    snapObj.value(QStringLiteral("source")).toString());
                snapshot.stats = statsFromJson(snapObj);
                publication.snapshots << snapshot;
            }
            record.publications << publication;
        }
        if (!record.publications.isEmpty())
        {
            record.published = true;
        }
        m_videos << record;
    }
}

void TableVideos::_saveInFile()
{
    QJsonArray videos;
    for (const VideoRecord &record : m_videos)
    {
        QJsonArray publications;
        for (const Publication &publication : record.publications)
        {
            QJsonArray snapshots;
            for (const StatSnapshot &snapshot : publication.snapshots)
            {
                QJsonObject snapObj = statsToJson(snapshot.stats);
                snapObj.insert(QStringLiteral("fetchDate"),
                               snapshot.fetchDate.toString(Qt::ISODate));
                snapObj.insert(QStringLiteral("source"),
                               AbstractSocialAccount::statSourceKey(snapshot.source));
                snapshots << snapObj;
            }
            publications << QJsonObject{
                {QStringLiteral("platformId"), publication.platformId},
                {QStringLiteral("postUrl"), publication.postUrl},
                {QStringLiteral("publishDate"), publication.publishDate.toString(Qt::ISODate)},
                {QStringLiteral("followersAtPublish"), publication.followersAtPublish},
                {QStringLiteral("snapshots"), snapshots},
            };
        }
        videos << QJsonObject{
            {QStringLiteral("id"), record.id.toString(QUuid::WithoutBraces)},
            {QStringLiteral("projectId"), record.projectId.toString(QUuid::WithoutBraces)},
            {QStringLiteral("shortCode"), record.shortCode},
            {QStringLiteral("generatedDate"), record.generatedDate.toString(Qt::ISODate)},
            {QStringLiteral("derivation"), record.derivation},
            {QStringLiteral("sourceVideoIds"), uuidsToJson(record.sourceVideoIds)},
            {QStringLiteral("propertyValueIds"), uuidsToJson(record.propertyValueIds)},
            {QStringLiteral("generatedValueIds"), uuidsToJson(record.generatedValueIds)},
            {QStringLiteral("statsValueIds"), uuidsToJson(record.statsValueIds)},
            {QStringLiteral("publications"), publications},
            {QStringLiteral("published"), record.published || !record.publications.isEmpty()},
        };
    }

    const QByteArray bytes = QJsonDocument{QJsonObject{
        {QStringLiteral("nextShortCode"), m_nextShortCode},
        {QStringLiteral("videos"), videos},
    }}.toJson(QJsonDocument::Indented);

    // Keep a backup of the previous non-empty file before atomically replacing it.
    if (QFileInfo{m_filePath}.size() > 0)
    {
        QFile prev{m_filePath};
        if (prev.open(QFile::ReadOnly))
        {
            const QByteArray prevBytes = prev.readAll();
            prev.close();
            QJsonParseError prevErr;
            const QJsonDocument prevDoc = QJsonDocument::fromJson(prevBytes, &prevErr);
            if (prevErr.error == QJsonParseError::NoError && prevDoc.isObject())
            {
                QSaveFile bak{m_filePath + QStringLiteral(".bak")};
                if (bak.open(QIODevice::WriteOnly) && bak.write(prevBytes) == prevBytes.size())
                {
                    bak.commit();
                }
            }
        }
    }

    QSaveFile file{m_filePath};
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
    {
        file.cancelWriting();
        return;
    }
    file.commit();
}
