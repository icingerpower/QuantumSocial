#ifndef WORLD3DLEARNINGJOURNAL_H
#define WORLD3DLEARNINGJOURNAL_H

#include <QList>
#include <QString>

namespace World3d
{

// Persistent working-directory knowledge base (<workingDir>/world3d_learning_journal.json)
// recording failure patterns across image/video/3D attempts and which escalation fixes
// actually solved them. Fed into Steps 8 & 9 (prompt tweak -> image regen -> scene change)
// so the workflow learns across clips and across projects.
class World3dLearningJournal
{
public:
    struct Entry
    {
        QString timestamp;
        QString category;       // e.g. "anatomy", "motion_freeze", "combat_complexity", "framing", "style_drift", "policy_rejection"
        QString symptom;        // Observed failure reason / QA note
        int fixTier = 1;        // 1 = text prompt tweak, 2 = image regen, 3 = scene redesign
        QString fixApplied;     // What prompt/image/scene change was tried
        bool resolved = false;  // True when the fix made the blocking step pass
        QString styleId;
        QString generatorId;
    };

    explicit World3dLearningJournal(const QString &workingDirPath);

    QString filePath() const { return m_filePath; }
    const QList<Entry> &entries() const { return m_entries; }

    void reload();
    bool save() const;

    void recordAttempt(const QString &category,
                       const QString &symptom,
                       int fixTier,
                       const QString &fixApplied,
                       bool resolved,
                       const QString &styleId = {},
                       const QString &generatorId = {});

    // Heuristic category classifier from raw QA/provider failure reason.
    static QString classifyFailure(const QString &reason);

    // Builds a concise bulleted memory block of proven fixes (and failed fixes to avoid)
    // for injection into CLI escalation prompts.
    QString buildPromptGuidance(const QString &categoryFilter = {},
                                const QString &styleId = {},
                                int maxEntries = 10) const;

private:
    QString m_filePath;
    QList<Entry> m_entries;
};

} // namespace World3d

#endif // WORLD3DLEARNINGJOURNAL_H
