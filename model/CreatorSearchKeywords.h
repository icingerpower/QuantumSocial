#ifndef CREATORSEARCHKEYWORDS_H
#define CREATORSEARCHKEYWORDS_H

#include <QAbstractTableModel>
#include <QDate>
#include <QList>
#include <QString>
#include <QStringList>

// User-curated TikTok Creator Search Insights keywords — high-intent female
// shopping/styling search queries with:
//   - Optional seasonal gating (Spring, Summer, Autumn, Winter; empty = year-round)
//   - Optional dedicated Strategy / Visual Rule override for queries that require
//     a specific format or scene (e.g. "Walking confidently in high heels" ->
//     full-length walking stride; "Work heels for women" -> office tailored styling;
//     "Boots styles" -> multi-product roundup)
//   - Strict product-compatibility gating (color, footwear type, shaft height,
//     toe shape, material, occasion, and third-party brand guard) so a keyword
//     NEVER attaches to an incompatible product.
//
// Persisted in <workingDir>/creator_search_keywords.json.
// Displayed in a QTableView inside PaneInspiration with columns:
//   0 — Creator Search Keyword
//   1 — Seasons (optional; checkable Spring / Summer / Autumn / Winter)
//   2 — Strategy / Rule (optional; Auto or specialized strategy preset)
//   3 — Origin (Human / AI)
class CreatorSearchKeywords : public QAbstractTableModel
{
    Q_OBJECT

public:
    static constexpr int IND_KEYWORD{0};
    static constexpr int IND_SEASONS{1};
    static constexpr int IND_STRATEGY{2};
    static constexpr int IND_SOURCE{3};

    static const QString SOURCE_HUMAN;
    static const QString SOURCE_AI;
    static const QStringList SEASONS;          // {"Spring", "Summer", "Autumn", "Winter"}
    static const QStringList STRATEGY_IDS;     // Canonical selectable strategy IDs
    static const QStringList STRATEGY_LABELS;  // Display labels including "Auto (All)"

    static constexpr int RoleSeasonsList = Qt::UserRole + 10;
    static constexpr int RoleStrategyId = Qt::UserRole + 11;    // First selected strategy ID (legacy)
    static constexpr int RoleStrategiesList = Qt::UserRole + 12; // QStringList of canonical strategy IDs

    struct Item
    {
        QString keyword;
        QStringList seasons;    // Canonical subset of SEASONS; empty = All seasons (evergreen)
        QStringList strategies; // Canonical subset of STRATEGY_IDS; empty = Auto (All strategies)
        QString source;
    };

    struct KeywordMatch
    {
        QString keyword;
        QString strategyId;      // Effective strategy ID (explicit or auto-inferred from intent)
        QString visualDirective; // Concrete visual/scene/motion rule injected into planner & Step 1
    };

    explicit CreatorSearchKeywords(const QString &workingDirectory, QObject *parent = nullptr);

    // QAbstractTableModel interface
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    bool removeRows(int row, int count, const QModelIndex &parent = QModelIndex()) override;

    QList<Item> items() const { return m_items; }
    QStringList keywords(bool onlyHuman = false) const;
    QStringList activeKeywordsForDate(const QDate &date = {}, bool onlyHuman = false) const;

    // Appends one keyword (trimmed, deduped case-insensitively) and persists immediately.
    void addKeyword(const QString &keyword,
                    const QStringList &seasons = {},
                    const QString &source = QStringLiteral("Human"),
                    const QStringList &strategies = {});
    void addKeyword(const QString &keyword,
                    const QStringList &seasons,
                    const QString &source,
                    const QString &singleStrategy);
    void addRow(const QString &source = QStringLiteral("Human"));
    void removeKeyword(int row);

    static QStringList normalizeSeasons(const QStringList &rawSeasons);
    static QString normalizeStrategyId(const QString &rawStrategy);
    static QStringList normalizeStrategies(const QStringList &rawStrategies);
    static QString strategyDisplayLabel(const QString &strategyId);
    static QString strategiesDisplayText(const QStringList &strategyIds);
    static QString inferStrategyIdForKeyword(const QString &keyword);
    static QString visualDirectiveForStrategy(const QString &strategyId, const QString &keyword);
    static QString currentSeasonName(const QDate &date = {});

    // Strict eligibility check: returns true ONLY when the product actually satisfies
    // all type, color, height, toe-shape, material, occasion, and brand constraints
    // implied by the keyword (preventing e.g. "Outfit with white heels" on black shoes
    // or "Outfit with fur boots" when no fur boots exist).
    static bool isProductCompatibleWithKeyword(const QString &keyword,
                                               const QString &productSummary,
                                               const QString &productCategory = {},
                                               const QString &strategyId = {},
                                               bool allowMultiProductRoundup = false);

    // Picks the best-matching compatible in-season Creator Search keyword + strategy override.
    // Returns an empty KeywordMatch if NO keyword cleanly fits this product (never forces a mismatch).
    KeywordMatch pickMatchForProduct(const QString &productSummary,
                                     const QString &productCategory = {},
                                     int slotSeed = 0,
                                     const QDate &date = {},
                                     bool allowMultiProductRoundup = false) const;

    QString pickKeywordForProduct(const QString &productSummary,
                                  const QString &productCategory = {},
                                  int slotSeed = 0,
                                  const QDate &date = {},
                                  bool allowMultiProductRoundup = false) const;

    // Ready-to-inject prompt section for PaneInspiration AI suggestions or PaneGeneration planning.
    QString asPromptSection(bool onlyHuman = false, const QDate &date = {}) const;

private:
    static const QStringList HEADER;
    QString m_filePath;
    QList<Item> m_items;

    void _loadFromFile();
    void _saveInFile() const;
};

#endif // CREATORSEARCHKEYWORDS_H
