#include "CreatorSearchKeywords.h"

#include <QBrush>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

#include "research/InspirationAdaptationMethod.h"

const QString CreatorSearchKeywords::SOURCE_HUMAN = QStringLiteral("Human");
const QString CreatorSearchKeywords::SOURCE_AI = QStringLiteral("AI");
const QStringList CreatorSearchKeywords::SEASONS = {
    QStringLiteral("Spring"),
    QStringLiteral("Summer"),
    QStringLiteral("Autumn"),
    QStringLiteral("Winter")
};
const QStringList CreatorSearchKeywords::STRATEGY_IDS = {
    QStringLiteral("walking_confidence_stride"),
    QStringLiteral("office_work_styling"),
    QStringLiteral("full_outfit_styling"),
    QStringLiteral("belief_opposition_cut"),
    QStringLiteral("outfit_upgrade_steps"),
    QStringLiteral("inspiring_outfit_quote"),
    QStringLiteral("multi_product_roundup")
};
const QStringList CreatorSearchKeywords::STRATEGY_LABELS = {
    QStringLiteral("Auto (All)"),
    QStringLiteral("Walking Confidence Stride"),
    QStringLiteral("Office / Work Styling"),
    QStringLiteral("Full-Outfit Styling"),
    QStringLiteral("Belief Opposition (A -> B)"),
    QStringLiteral("Step-by-Step Upgrade"),
    QStringLiteral("Inspiring Outfit Quote"),
    QStringLiteral("Multi-Product Roundup")
};
const QStringList CreatorSearchKeywords::HEADER = {
    QObject::tr("Creator Search Keyword"),
    QObject::tr("Seasons (optional)"),
    QObject::tr("Strategies (optional)"),
    QObject::tr("Origin")
};

namespace {

bool containsWholeWord(const QString &haystackLower, const QString &wordLower)
{
    const QRegularExpression re(QStringLiteral("\\b%1\\b").arg(QRegularExpression::escape(wordLower)));
    return re.match(haystackLower).hasMatch();
}

} // namespace

CreatorSearchKeywords::CreatorSearchKeywords(const QString &workingDirectory, QObject *parent)
    : QAbstractTableModel(parent)
    , m_filePath(QDir{workingDirectory}.filePath(QStringLiteral("creator_search_keywords.json")))
{
    _loadFromFile();
}

int CreatorSearchKeywords::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

int CreatorSearchKeywords::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : HEADER.size();
}

QVariant CreatorSearchKeywords::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size())
    {
        return {};
    }

    const Item &item = m_items.at(index.row());
    if (index.column() == IND_SEASONS)
    {
        if (role == RoleSeasonsList || role == Qt::EditRole)
        {
            return item.seasons;
        }
        if (role == Qt::DisplayRole)
        {
            return item.seasons.isEmpty()
                ? tr("All seasons")
                : item.seasons.join(QStringLiteral(", "));
        }
        if (role == Qt::ForegroundRole && item.seasons.isEmpty())
        {
            return QBrush(QColor(130, 130, 130));
        }
        if (role == Qt::FontRole && item.seasons.isEmpty())
        {
            QFont f;
            f.setItalic(true);
            return f;
        }
        if (role == Qt::ToolTipRole)
        {
            return tr("Click to check optional season(s) (Spring, Summer, Autumn, Winter). Leave unchecked for year-round keywords.");
        }
        return {};
    }

    if (index.column() == IND_STRATEGY)
    {
        const QStringList normStrats = normalizeStrategies(item.strategies);
        if (role == RoleStrategiesList || role == Qt::EditRole)
        {
            return normStrats;
        }
        if (role == RoleStrategyId)
        {
            return normStrats.isEmpty() ? QString{} : normStrats.first();
        }
        if (role == Qt::DisplayRole)
        {
            return strategiesDisplayText(normStrats);
        }
        if (role == Qt::ForegroundRole && normStrats.isEmpty())
        {
            return QBrush(QColor(130, 130, 130));
        }
        if (role == Qt::FontRole && normStrats.isEmpty())
        {
            QFont f;
            f.setItalic(true);
            return f;
        }
        if (role == Qt::ToolTipRole)
        {
            return tr("Click to check 0, 1, or multiple strategies for this search keyword. Leave all unchecked for Auto (rotates across all compatible strategies).");
        }
        return {};
    }

    if (role == Qt::DisplayRole || role == Qt::EditRole)
    {
        if (index.column() == IND_KEYWORD)
        {
            return item.keyword;
        }
        if (index.column() == IND_SOURCE)
        {
            return item.source;
        }
    }
    return {};
}

bool CreatorSearchKeywords::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size())
    {
        return false;
    }

    Item &item = m_items[index.row()];
    if (index.column() == IND_KEYWORD && role == Qt::EditRole)
    {
        const QString kw = value.toString().simplified();
        if (item.keyword == kw)
        {
            return false;
        }
        item.keyword = kw;
        emit dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole});
        _saveInFile();
        return true;
    }
    if (index.column() == IND_SEASONS && (role == Qt::EditRole || role == RoleSeasonsList))
    {
        QStringList raw;
        if (value.typeId() == QMetaType::QStringList)
        {
            raw = value.toStringList();
        }
        else
        {
            const QString s = value.toString().trimmed();
            if (!s.isEmpty() && s.compare(QLatin1String("All seasons"), Qt::CaseInsensitive) != 0)
            {
                raw = s.split(QRegularExpression(QStringLiteral("[,;/|]+")), Qt::SkipEmptyParts);
            }
        }
        const QStringList normalized = normalizeSeasons(raw);
        if (item.seasons == normalized)
        {
            return false;
        }
        item.seasons = normalized;
        emit dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole, RoleSeasonsList, Qt::ForegroundRole, Qt::FontRole});
        _saveInFile();
        return true;
    }
    if (index.column() == IND_STRATEGY
        && (role == Qt::EditRole || role == RoleStrategyId || role == RoleStrategiesList))
    {
        QStringList raw;
        if (value.typeId() == QMetaType::QStringList)
        {
            raw = value.toStringList();
        }
        else
        {
            const QString s = value.toString().trimmed();
            if (!s.isEmpty()
                && s.compare(QLatin1String("Auto (All)"), Qt::CaseInsensitive) != 0
                && s.compare(QLatin1String("Auto (Default)"), Qt::CaseInsensitive) != 0)
            {
                raw = s.split(QRegularExpression(QStringLiteral("[,;|]+")), Qt::SkipEmptyParts);
            }
        }
        const QStringList normalized = normalizeStrategies(raw);
        if (item.strategies == normalized)
        {
            return false;
        }
        item.strategies = normalized;
        emit dataChanged(index, index,
                         {Qt::DisplayRole, Qt::EditRole, RoleStrategyId, RoleStrategiesList,
                          Qt::ForegroundRole, Qt::FontRole});
        _saveInFile();
        return true;
    }
    if (index.column() == IND_SOURCE && role == Qt::EditRole)
    {
        const QString src = (value.toString().compare(SOURCE_AI, Qt::CaseInsensitive) == 0)
            ? SOURCE_AI
            : SOURCE_HUMAN;
        if (item.source == src)
        {
            return false;
        }
        item.source = src;
        emit dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole});
        _saveInFile();
        return true;
    }
    return false;
}

QVariant CreatorSearchKeywords::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Horizontal && role == Qt::DisplayRole
        && section >= 0 && section < HEADER.size())
    {
        return HEADER.at(section);
    }
    return {};
}

Qt::ItemFlags CreatorSearchKeywords::flags(const QModelIndex &index) const
{
    if (!index.isValid())
    {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable;
}

bool CreatorSearchKeywords::removeRows(int row, int count, const QModelIndex &parent)
{
    if (parent.isValid() || row < 0 || count <= 0 || row + count > m_items.size())
    {
        return false;
    }
    beginRemoveRows(QModelIndex(), row, row + count - 1);
    for (int i = 0; i < count; ++i)
    {
        m_items.removeAt(row);
    }
    endRemoveRows();
    _saveInFile();
    return true;
}

QStringList CreatorSearchKeywords::normalizeSeasons(const QStringList &rawSeasons)
{
    QSet<QString> seen;
    for (const QString &entry : rawSeasons)
    {
        const QString low = entry.trimmed().toLower();
        if (low == QLatin1String("spring") || low == QLatin1String("printemps"))
        {
            seen.insert(QStringLiteral("Spring"));
        }
        else if (low == QLatin1String("summer") || low == QLatin1String("ete") || low == QLatin1String("été"))
        {
            seen.insert(QStringLiteral("Summer"));
        }
        else if (low == QLatin1String("autumn") || low == QLatin1String("fall") || low == QLatin1String("automne"))
        {
            seen.insert(QStringLiteral("Autumn"));
        }
        else if (low == QLatin1String("winter") || low == QLatin1String("hiver"))
        {
            seen.insert(QStringLiteral("Winter"));
        }
    }
    QStringList out;
    for (const QString &s : SEASONS)
    {
        if (seen.contains(s))
        {
            out << s;
        }
    }
    return out;
}

QString CreatorSearchKeywords::normalizeStrategyId(const QString &rawStrategy)
{
    const QString low = rawStrategy.trimmed().toLower();
    if (low.isEmpty() || low == QLatin1String("auto")
        || low == QLatin1String("auto (default)") || low == QLatin1String("auto (all)"))
    {
        return {};
    }
    if (low == QLatin1String("walking_confidence_stride") || low.contains(QLatin1String("walking")))
    {
        return QStringLiteral("walking_confidence_stride");
    }
    if (low == QLatin1String("office_work_styling") || low.contains(QLatin1String("office")) || low.contains(QLatin1String("work")))
    {
        return QStringLiteral("office_work_styling");
    }
    if (low == QLatin1String("full_outfit_styling") || low.contains(QLatin1String("full-outfit")) || low.contains(QLatin1String("full outfit")))
    {
        return QStringLiteral("full_outfit_styling");
    }
    if (low == QLatin1String("belief_opposition_cut") || low.contains(QLatin1String("opposition")))
    {
        return QStringLiteral("belief_opposition_cut");
    }
    if (low == QLatin1String("outfit_upgrade_steps") || low.contains(QLatin1String("upgrade")) || low.contains(QLatin1String("step")))
    {
        return QStringLiteral("outfit_upgrade_steps");
    }
    if (low == QLatin1String("inspiring_outfit_quote") || low.contains(QLatin1String("inspiring")) || low.contains(QLatin1String("quote")))
    {
        return QStringLiteral("inspiring_outfit_quote");
    }
    if (low == QLatin1String("multi_product_roundup") || low.contains(QLatin1String("multi-product")) || low.contains(QLatin1String("roundup")))
    {
        return QStringLiteral("multi_product_roundup");
    }
    return {};
}

QStringList CreatorSearchKeywords::normalizeStrategies(const QStringList &rawStrategies)
{
    QSet<QString> seen;
    for (const QString &raw : rawStrategies)
    {
        const QString norm = normalizeStrategyId(raw);
        if (!norm.isEmpty())
        {
            seen.insert(norm);
        }
    }
    QStringList out;
    for (const QString &id : STRATEGY_IDS)
    {
        if (seen.contains(id))
        {
            out << id;
        }
    }
    return out;
}

QString CreatorSearchKeywords::strategyDisplayLabel(const QString &strategyId)
{
    const QString norm = normalizeStrategyId(strategyId);
    if (norm == QLatin1String("walking_confidence_stride")) return QStringLiteral("Walking Confidence Stride");
    if (norm == QLatin1String("office_work_styling")) return QStringLiteral("Office / Work Styling");
    if (norm == QLatin1String("full_outfit_styling")) return QStringLiteral("Full-Outfit Styling");
    if (norm == QLatin1String("belief_opposition_cut")) return QStringLiteral("Belief Opposition (A -> B)");
    if (norm == QLatin1String("outfit_upgrade_steps")) return QStringLiteral("Step-by-Step Upgrade");
    if (norm == QLatin1String("inspiring_outfit_quote")) return QStringLiteral("Inspiring Outfit Quote");
    if (norm == QLatin1String("multi_product_roundup")) return QStringLiteral("Multi-Product Roundup");
    return QStringLiteral("Auto (All)");
}

QString CreatorSearchKeywords::strategiesDisplayText(const QStringList &strategyIds)
{
    const QStringList norm = normalizeStrategies(strategyIds);
    if (norm.isEmpty())
    {
        return QStringLiteral("Auto (All)");
    }
    QStringList labels;
    for (const QString &id : norm)
    {
        labels << strategyDisplayLabel(id);
    }
    return labels.join(QStringLiteral(", "));
}

QString CreatorSearchKeywords::inferStrategyIdForKeyword(const QString &keyword)
{
    const QString low = keyword.trimmed().toLower();
    if (low.isEmpty())
    {
        return {};
    }
    if (low.contains(QLatin1String("walk")) || low.contains(QLatin1String("confidently")))
    {
        return QStringLiteral("walking_confidence_stride");
    }
    if (containsWholeWord(low, QStringLiteral("work")) || low.contains(QLatin1String("office")))
    {
        return QStringLiteral("office_work_styling");
    }
    if (low.contains(QLatin1String("boots styles")) || low.contains(QLatin1String("heel styles"))
        || low.contains(QLatin1String("shoe styles")) || low.contains(QLatin1String("types of ")))
    {
        return QStringLiteral("multi_product_roundup");
    }
    if (low.contains(QLatin1String(" vs ")) || low.contains(QLatin1String(" or "))
        || low.contains(QLatin1String("pointy")) || low.contains(QLatin1String("kitten")))
    {
        return QStringLiteral("belief_opposition_cut");
    }
    if (low.contains(QLatin1String("upgrade")) || low.contains(QLatin1String("how to style")))
    {
        return QStringLiteral("outfit_upgrade_steps");
    }
    if (low.contains(QLatin1String("outfit with")))
    {
        return QStringLiteral("full_outfit_styling");
    }
    return {};
}

QString CreatorSearchKeywords::visualDirectiveForStrategy(const QString &strategyId, const QString &keyword)
{
    const QString norm = normalizeStrategyId(strategyId);
    if (norm == QLatin1String("walking_confidence_stride"))
    {
        return QStringLiteral(
            "UNIQUE SEARCH STRATEGY (Walking Confidence Stride for \"%1\"): "
            "Do NOT use a static seated bench or mirror-standing pose. Frame a full-length editorial "
            "hallway or daylight city sidewalk stride with smooth tracking camera motion showing poised "
            "heel-to-toe confident walking posture, paired with a crisp practical posture cue in the hook/caption.")
            .arg(keyword);
    }
    if (norm == QLatin1String("office_work_styling"))
    {
        return QStringLiteral(
            "UNIQUE SEARCH STRATEGY (Office / Work Styling for \"%1\"): "
            "Style a polished women's workwear outfit (tailored wide-leg trousers or pencil midi skirt, "
            "structured blazer or wool coat, structured leather work tote, modern bright office lobby or "
            "city street). Keep framing 100% professional, wearable, and female-saveable.")
            .arg(keyword);
    }
    if (norm == QLatin1String("full_outfit_styling"))
    {
        return QStringLiteral(
            "UNIQUE SEARCH STRATEGY (Full-Outfit Styling for \"%1\"): "
            "Show a complete head-to-toe wearable women's outfit built harmoniously around the exact "
            "featured footwear (matching coat/bag/trousers/dress proportions in natural daylight) so viewers "
            "searching for outfit inspiration immediately bookmark the look.")
            .arg(keyword);
    }
    if (norm == QLatin1String("belief_opposition_cut"))
    {
        return QStringLiteral(
            "UNIQUE SEARCH STRATEGY (Belief Opposition A -> B for \"%1\"): "
            "Contrast a plain/ordinary alternative silhouette in Beat 1 against our exact sharp catalog "
            "footwear in Beat 2 within the same wearable outfit to spark female styling comments.")
            .arg(keyword);
    }
    if (norm == QLatin1String("outfit_upgrade_steps"))
    {
        return QStringLiteral(
            "UNIQUE SEARCH STRATEGY (Step-by-Step Upgrade for \"%1\"): "
            "Show a clear progressive outfit transformation ending on our exact catalog footwear.")
            .arg(keyword);
    }
    if (norm == QLatin1String("inspiring_outfit_quote"))
    {
        return QStringLiteral(
            "UNIQUE SEARCH STRATEGY (Inspiring Outfit Quote for \"%1\"): "
            "Deliver a 5-second quiet-luxury aspirational full-outfit editorial look featuring our exact "
            "catalog footwear paired with a short, save-worthy feminine style quote.")
            .arg(keyword);
    }
    if (norm == QLatin1String("multi_product_roundup"))
    {
        return QStringLiteral(
            "UNIQUE SEARCH STRATEGY (Multi-Product Roundup for \"%1\"): "
            "Compare multiple distinct silhouettes/styles clearly across slides or beats so searchers "
            "exploring different styles see a real visual guide.")
            .arg(keyword);
    }
    return {};
}

QString CreatorSearchKeywords::currentSeasonName(const QDate &date)
{
    const QDate d = date.isValid() ? date : InspirationAdaptationMethod::effectiveCurrentDate();
    const int m = d.month();
    if (m >= 3 && m <= 5) return QStringLiteral("Spring");
    if (m >= 6 && m <= 8) return QStringLiteral("Summer");
    if (m >= 9 && m <= 11) return QStringLiteral("Autumn");
    return QStringLiteral("Winter");
}

bool CreatorSearchKeywords::isProductCompatibleWithKeyword(const QString &keyword,
                                                           const QString &productSummary,
                                                           const QString &productCategory,
                                                           const QString &strategyId,
                                                           bool allowMultiProductRoundup)
{
    const QString kwLow = keyword.trimmed().toLower();
    const QString prodLow = (productSummary + QLatin1Char(' ') + productCategory).trimmed().toLower();
    if (kwLow.isEmpty() || prodLow.isEmpty())
    {
        return false;
    }

    // 0. Must be footwear (block non-shoe catalog items such as swimwear/abayas/kaftans/dresses)
    const bool isFootwearProduct = prodLow.contains(QLatin1String("heel"))
        || prodLow.contains(QLatin1String("boot"))
        || prodLow.contains(QLatin1String("pump"))
        || prodLow.contains(QLatin1String("stiletto"))
        || prodLow.contains(QLatin1String("sandal"))
        || prodLow.contains(QLatin1String("mule"))
        || prodLow.contains(QLatin1String("slingback"))
        || prodLow.contains(QLatin1String("shoe"));
    if (!isFootwearProduct)
    {
        return false;
    }

    // 1. Third-party trademarked brand guard: never attach another brand's search term
    //    unless our product literally carries that brand name.
    static const QStringList kThirdPartyBrands = {
        QStringLiteral("irregular choice"),
        QStringLiteral("louboutin"),
        QStringLiteral("christian louboutin"),
        QStringLiteral("jimmy choo"),
        QStringLiteral("manolo blahnik"),
        QStringLiteral("saint laurent"),
        QStringLiteral("ysl"),
        QStringLiteral("gucci"),
        QStringLiteral("prada"),
        QStringLiteral("valentino"),
        QStringLiteral("steve madden"),
        QStringLiteral("zara"),
        QStringLiteral("ugg")
    };
    for (const QString &brand : kThirdPartyBrands)
    {
        if (kwLow.contains(brand) && !prodLow.contains(brand))
        {
            return false;
        }
    }

    // 2. Multi-product roundup guard (e.g. "Boots styles" requires multi-product/carousel format)
    const QString effectiveStrat = !normalizeStrategyId(strategyId).isEmpty()
        ? normalizeStrategyId(strategyId)
        : inferStrategyIdForKeyword(keyword);
    if (effectiveStrat == QLatin1String("multi_product_roundup") && !allowMultiProductRoundup)
    {
        return false;
    }

    // 3. Footwear category gate
    const bool prodIsBoot = prodLow.contains(QLatin1String("boot"));
    const bool prodIsSandal = prodLow.contains(QLatin1String("sandal"))
        || prodLow.contains(QLatin1String("mule"))
        || prodLow.contains(QLatin1String("slide"));
    const bool prodIsHeelOrPump = prodLow.contains(QLatin1String("heel"))
        || prodLow.contains(QLatin1String("pump"))
        || prodLow.contains(QLatin1String("stiletto"))
        || prodLow.contains(QLatin1String("slingback"));

    const bool kwRequiresBoot = containsWholeWord(kwLow, QStringLiteral("boot"))
        || containsWholeWord(kwLow, QStringLiteral("boots"));
    const bool kwRequiresSandal = containsWholeWord(kwLow, QStringLiteral("sandal"))
        || containsWholeWord(kwLow, QStringLiteral("sandals"));
    const bool kwRequiresPump = containsWholeWord(kwLow, QStringLiteral("pump"))
        || containsWholeWord(kwLow, QStringLiteral("pumps"));
    const bool kwRequiresHeel = containsWholeWord(kwLow, QStringLiteral("heel"))
        || containsWholeWord(kwLow, QStringLiteral("heels"))
        || kwLow.contains(QLatin1String("stiletto"));

    if (kwRequiresBoot && !prodIsBoot) return false;
    if (kwRequiresSandal && !prodIsSandal) return false;
    if (kwRequiresPump && !prodIsHeelOrPump) return false;
    if (kwRequiresHeel && !kwRequiresBoot && prodIsBoot && !kwLow.contains(QLatin1String("walking")))
    {
        // "Outfit with white heels" / "Work heels for women" -> pumps/sandals, not thigh-high boots
        return false;
    }

    // 4. Shaft height gate ("long boots", "tall boots", "thigh", "knee")
    if (kwLow.contains(QLatin1String("long boot")) || kwLow.contains(QLatin1String("tall boot"))
        || kwLow.contains(QLatin1String("thigh")) || kwLow.contains(QLatin1String("knee")))
    {
        const bool isTallBoot = prodLow.contains(QLatin1String("thigh"))
            || prodLow.contains(QLatin1String("knee"))
            || prodLow.contains(QLatin1String("tall"))
            || prodLow.contains(QLatin1String("long"))
            || prodLow.contains(QLatin1String("over"));
        if (!isTallBoot) return false;
    }

    // 5. Toe shape gate ("pointy" / "pointed")
    if (kwLow.contains(QLatin1String("pointy")) || kwLow.contains(QLatin1String("pointed")))
    {
        const bool isPointed = prodLow.contains(QLatin1String("point"))
            || prodLow.contains(QLatin1String("stiletto"));
        if (!isPointed) return false;
    }

    // 6. Material gate ("fur", "shearling", "fleece", "suede", "patent", "velvet")
    if (containsWholeWord(kwLow, QStringLiteral("fur")) || kwLow.contains(QLatin1String("shearling"))
        || kwLow.contains(QLatin1String("fleece")))
    {
        const bool hasFur = containsWholeWord(prodLow, QStringLiteral("fur"))
            || prodLow.contains(QLatin1String("shearling"))
            || prodLow.contains(QLatin1String("fleece"))
            || prodLow.contains(QLatin1String("fluffy"));
        if (!hasFur) return false;
    }
    if (kwLow.contains(QLatin1String("suede")) && !prodLow.contains(QLatin1String("suede"))) return false;
    if (kwLow.contains(QLatin1String("patent")) && !prodLow.contains(QLatin1String("patent")) && !prodLow.contains(QLatin1String("glossy"))) return false;

    // 7. Color / print gate (never put "white heels" on black shoes, etc.)
    struct ColorGate { QString kwTok; QStringList prodToks; };
    static const QList<ColorGate> kColorGates = {
        {QStringLiteral("white"), {QStringLiteral("white"), QStringLiteral("ivory"), QStringLiteral("cream")}},
        {QStringLiteral("black"), {QStringLiteral("black")}},
        {QStringLiteral("red"), {QStringLiteral("red"), QStringLiteral("burgundy"), QStringLiteral("wine"), QStringLiteral("crimson")}},
        {QStringLiteral("burgundy"), {QStringLiteral("burgundy"), QStringLiteral("wine"), QStringLiteral("maroon"), QStringLiteral("dark red")}},
        {QStringLiteral("beige"), {QStringLiteral("beige"), QStringLiteral("nude"), QStringLiteral("taupe"), QStringLiteral("cream")}},
        {QStringLiteral("nude"), {QStringLiteral("nude"), QStringLiteral("beige"), QStringLiteral("cream"), QStringLiteral("tan")}},
        {QStringLiteral("gold"), {QStringLiteral("gold"), QStringLiteral("champagne"), QStringLiteral("bronze")}},
        {QStringLiteral("silver"), {QStringLiteral("silver"), QStringLiteral("metallic")}},
        {QStringLiteral("pink"), {QStringLiteral("pink"), QStringLiteral("fuchsia"), QStringLiteral("rose")}},
        {QStringLiteral("blue"), {QStringLiteral("blue"), QStringLiteral("navy")}},
        {QStringLiteral("leopard"), {QStringLiteral("leopard"), QStringLiteral("cheetah"), QStringLiteral("animal")}},
        {QStringLiteral("cheetah"), {QStringLiteral("cheetah"), QStringLiteral("leopard"), QStringLiteral("animal")}}
    };
    for (const auto &cg : kColorGates)
    {
        if (containsWholeWord(kwLow, cg.kwTok))
        {
            bool matchedColor = false;
            for (const QString &pt : cg.prodToks)
            {
                if (prodLow.contains(pt))
                {
                    matchedColor = true;
                    break;
                }
            }
            if (!matchedColor) return false;
        }
    }

    // 8. Occasion gate: "Work heels for women" / office_work_styling requires office-wearable
    //    classic pumps/slingbacks (blocks rainbow, glitter, neon, thigh-high, party platforms).
    if (effectiveStrat == QLatin1String("office_work_styling")
        || containsWholeWord(kwLow, QStringLiteral("work"))
        || kwLow.contains(QLatin1String("office")))
    {
        static const QStringList kNonOfficeTokens = {
            QStringLiteral("rainbow"),
            QStringLiteral("multicolor"),
            QStringLiteral("glitter"),
            QStringLiteral("rhinestone"),
            QStringLiteral("thigh-high"),
            QStringLiteral("thigh high"),
            QStringLiteral("neon"),
            QStringLiteral("fairy"),
            QStringLiteral("clear"),
            QStringLiteral("transparent")
        };
        for (const QString &bad : kNonOfficeTokens)
        {
            if (prodLow.contains(bad)) return false;
        }
        if (prodIsBoot && !prodLow.contains(QLatin1String("ankle")))
        {
            return false;
        }
    }

    return true;
}

QStringList CreatorSearchKeywords::keywords(bool onlyHuman) const
{
    QStringList out;
    for (const Item &item : m_items)
    {
        if (item.keyword.isEmpty()) continue;
        if (onlyHuman && item.source != SOURCE_HUMAN) continue;
        out << item.keyword;
    }
    return out;
}

QStringList CreatorSearchKeywords::activeKeywordsForDate(const QDate &date, bool onlyHuman) const
{
    const QString seasonNow = currentSeasonName(date);
    QStringList out;
    for (const Item &item : m_items)
    {
        if (item.keyword.isEmpty()) continue;
        if (onlyHuman && item.source != SOURCE_HUMAN) continue;
        if (item.seasons.isEmpty() || item.seasons.contains(seasonNow))
        {
            out << item.keyword;
        }
    }
    return out;
}

void CreatorSearchKeywords::addKeyword(const QString &keyword,
                                       const QStringList &seasons,
                                       const QString &source,
                                       const QStringList &strategies)
{
    const QString clean = keyword.simplified();
    if (clean.isEmpty())
    {
        return;
    }
    for (const Item &existing : m_items)
    {
        if (existing.keyword.compare(clean, Qt::CaseInsensitive) == 0)
        {
            return;
        }
    }
    const QString normSrc = (source.compare(SOURCE_AI, Qt::CaseInsensitive) == 0)
        ? SOURCE_AI
        : SOURCE_HUMAN;
    const int row = m_items.size();
    beginInsertRows(QModelIndex(), row, row);
    m_items.append(Item{clean, normalizeSeasons(seasons), normalizeStrategies(strategies), normSrc});
    endInsertRows();
    _saveInFile();
}

void CreatorSearchKeywords::addKeyword(const QString &keyword,
                                       const QStringList &seasons,
                                       const QString &source,
                                       const QString &singleStrategy)
{
    addKeyword(keyword, seasons, source,
               singleStrategy.trimmed().isEmpty() ? QStringList{} : QStringList{singleStrategy});
}

void CreatorSearchKeywords::addRow(const QString &source)
{
    const QString normSrc = (source.compare(SOURCE_AI, Qt::CaseInsensitive) == 0)
        ? SOURCE_AI
        : SOURCE_HUMAN;
    const int row = m_items.size();
    beginInsertRows(QModelIndex(), row, row);
    m_items.append(Item{QString{}, {}, {}, normSrc});
    endInsertRows();
    _saveInFile();
}

void CreatorSearchKeywords::removeKeyword(int row)
{
    removeRows(row, 1);
}

CreatorSearchKeywords::KeywordMatch CreatorSearchKeywords::pickMatchForProduct(
    const QString &productSummary,
    const QString &productCategory,
    int slotSeed,
    const QDate &date,
    bool allowMultiProductRoundup) const
{
    const QString seasonNow = currentSeasonName(date);
    const QString haystack = (productSummary + QLatin1Char(' ') + productCategory).toLower();
    static const QRegularExpression wordRe(QStringLiteral("[a-z0-9]{3,}"));
    QSet<QString> prodTokens;
    auto it = wordRe.globalMatch(haystack);
    while (it.hasNext())
    {
        prodTokens.insert(it.next().captured(0));
    }

    struct ScoredItem
    {
        Item item;
        QStringList compatibleStrategies; // Non-empty list (may contain "" for Auto)
        int score = 0;
    };
    QList<ScoredItem> eligible;
    int bestScore = -1;

    for (const Item &item : m_items)
    {
        if (item.keyword.isEmpty()) continue;
        if (!item.seasons.isEmpty() && !item.seasons.contains(seasonNow)) continue;

        const QStringList configured = normalizeStrategies(item.strategies);
        QStringList compatStrats;
        if (!configured.isEmpty())
        {
            for (const QString &st : configured)
            {
                if (isProductCompatibleWithKeyword(item.keyword, productSummary, productCategory,
                                                   st, allowMultiProductRoundup))
                {
                    compatStrats << st;
                }
            }
        }
        else
        {
            const QString inferred = inferStrategyIdForKeyword(item.keyword);
            if (isProductCompatibleWithKeyword(item.keyword, productSummary, productCategory,
                                               inferred, allowMultiProductRoundup))
            {
                compatStrats << inferred;
            }
        }

        if (compatStrats.isEmpty())
        {
            continue;
        }

        const QString kwLow = item.keyword.toLower();
        int score = 1; // Passed strict compatibility gate
        // Ignore store-wide generic filler words ("women", "for", "with", "and", "the")
        // so one keyword like "Work heels for women" does not artificially outscore
        // other valid keywords on every product title containing "Women".
        static const QSet<QString> kGenericStopTokens = {
            QStringLiteral("women"), QStringLiteral("womens"), QStringLiteral("woman"),
            QStringLiteral("for"), QStringLiteral("with"), QStringLiteral("and"),
            QStringLiteral("the"), QStringLiteral("outfit")
        };
        auto kwIt = wordRe.globalMatch(kwLow);
        while (kwIt.hasNext())
        {
            const QString tok = kwIt.next().captured(0);
            if (!kGenericStopTokens.contains(tok) && prodTokens.contains(tok))
            {
                score += 2;
            }
        }
        // Prefer more specific matches (color/height/toe) over broad generic keywords
        if (haystack.contains(QLatin1String("boot")) && kwLow.contains(QLatin1String("boot"))) score += 3;
        if (kwLow.contains(QLatin1String("pointy")) || kwLow.contains(QLatin1String("long boot"))) score += 2;
        if (containsWholeWord(kwLow, QStringLiteral("white"))) score += 4;

        if (score > bestScore)
        {
            bestScore = score;
        }
        eligible.append(ScoredItem{item, compatStrats, score});
    }

    if (eligible.isEmpty())
    {
        return {};
    }

    // Rotate across top-scoring compatible keywords (within 2 points of best) for natural variety,
    // AND rotate across all checked compatible strategies on that keyword so every strategy gets tested.
    QList<ScoredItem> topPool;
    for (const auto &si : eligible)
    {
        if (si.score >= bestScore - 2)
        {
            topPool.append(si);
        }
    }
    const int seedAbs = qAbs(slotSeed);
    const ScoredItem &picked = topPool.at(seedAbs % topPool.size());
    const int stratIdx = (seedAbs / qMax(1, int(topPool.size()))) % picked.compatibleStrategies.size();
    const QString chosenStrat = picked.compatibleStrategies.at(stratIdx);
    KeywordMatch out;
    out.keyword = picked.item.keyword;
    out.strategyId = chosenStrat;
    out.visualDirective = visualDirectiveForStrategy(chosenStrat, picked.item.keyword);
    return out;
}

QString CreatorSearchKeywords::pickKeywordForProduct(const QString &productSummary,
                                                     const QString &productCategory,
                                                     int slotSeed,
                                                     const QDate &date,
                                                     bool allowMultiProductRoundup) const
{
    return pickMatchForProduct(productSummary, productCategory, slotSeed, date, allowMultiProductRoundup).keyword;
}

QString CreatorSearchKeywords::asPromptSection(bool onlyHuman, const QDate &date) const
{
    const QString seasonNow = currentSeasonName(date);
    const QStringList active = activeKeywordsForDate(date, onlyHuman);
    if (active.isEmpty())
    {
        return {};
    }
    QString out = QStringLiteral(
        "\nTIKTOK CREATOR SEARCH INSIGHTS KEYWORDS (Active for %1 — high female shopping search intent):\n"
        "Only target a search keyword when it genuinely matches the exact product (color, footwear type, "
        "material, and occasion). When a slot has an assigned Creator Search keyword, weave that exact phrase "
        "naturally into BOTH the on-screen hook/overlay text (TikTok OCR signal) AND the opening sentence of \"description\".\n"
        "Active keywords:\n")
        .arg(seasonNow);
    for (const QString &kw : active)
    {
        out += QStringLiteral("  - %1\n").arg(kw);
    }
    return out;
}

void CreatorSearchKeywords::_loadFromFile()
{
    QFile f{m_filePath};
    if (!f.open(QIODevice::ReadOnly))
    {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    QJsonArray arr;
    if (doc.isObject())
    {
        arr = doc.object().value(QStringLiteral("keywords")).toArray();
    }
    else if (doc.isArray())
    {
        arr = doc.array();
    }

    m_items.clear();
    for (const QJsonValue &v : arr)
    {
        const QJsonObject obj = v.toObject();
        const QString kw = obj.value(QStringLiteral("keyword")).toString().simplified();
        if (kw.isEmpty()) continue;
        QStringList rawSeasons;
        for (const QJsonValue &sv : obj.value(QStringLiteral("seasons")).toArray())
        {
            rawSeasons << sv.toString();
        }
        QStringList rawStrats;
        if (obj.value(QStringLiteral("strategies")).isArray())
        {
            for (const QJsonValue &sv : obj.value(QStringLiteral("strategies")).toArray())
            {
                rawStrats << sv.toString();
            }
        }
        else if (obj.contains(QStringLiteral("strategy")))
        {
            rawStrats << obj.value(QStringLiteral("strategy")).toString();
        }
        const QString src = (obj.value(QStringLiteral("source")).toString().compare(SOURCE_AI, Qt::CaseInsensitive) == 0)
            ? SOURCE_AI
            : SOURCE_HUMAN;
        m_items.append(Item{kw, normalizeSeasons(rawSeasons), normalizeStrategies(rawStrats), src});
    }
}

void CreatorSearchKeywords::_saveInFile() const
{
    QJsonArray arr;
    for (const Item &item : m_items)
    {
        if (item.keyword.trimmed().isEmpty())
        {
            continue;
        }
        QJsonObject o{
            {QStringLiteral("keyword"), item.keyword.trimmed()},
            {QStringLiteral("seasons"), QJsonArray::fromStringList(normalizeSeasons(item.seasons))},
            {QStringLiteral("source"), item.source.isEmpty() ? SOURCE_HUMAN : item.source}
        };
        const QStringList normStrats = normalizeStrategies(item.strategies);
        if (!normStrats.isEmpty())
        {
            o.insert(QStringLiteral("strategies"), QJsonArray::fromStringList(normStrats));
        }
        arr.append(o);
    }
    QJsonObject root{
        {QStringLiteral("schemaVersion"), 1},
        {QStringLiteral("keywords"), arr}
    };
    QSaveFile sf{m_filePath};
    if (sf.open(QIODevice::WriteOnly))
    {
        sf.write(QJsonDocument{root}.toJson(QJsonDocument::Indented));
        sf.commit();
    }
}
