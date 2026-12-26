#include "World3dLearningJournal.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace World3d
{

World3dLearningJournal::World3dLearningJournal(const QString &workingDirPath)
    : m_filePath(QDir(workingDirPath).absoluteFilePath(QStringLiteral("world3d_learning_journal.json")))
{
    reload();
}

void World3dLearningJournal::reload()
{
    m_entries.clear();
    QFile f(m_filePath);
    if (!f.open(QIODevice::ReadOnly))
    {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    for (const QJsonValue &v : root.value(QStringLiteral("entries")).toArray())
    {
        const QJsonObject o = v.toObject();
        Entry e;
        e.timestamp = o.value(QStringLiteral("timestamp")).toString();
        e.category = o.value(QStringLiteral("category")).toString();
        e.symptom = o.value(QStringLiteral("symptom")).toString();
        e.fixTier = o.value(QStringLiteral("fixTier")).toInt(1);
        e.fixApplied = o.value(QStringLiteral("fixApplied")).toString();
        e.resolved = o.value(QStringLiteral("resolved")).toBool(false);
        e.styleId = o.value(QStringLiteral("styleId")).toString();
        e.generatorId = o.value(QStringLiteral("generatorId")).toString();
        if (!e.category.isEmpty() || !e.symptom.isEmpty())
        {
            m_entries << e;
        }
    }
}

bool World3dLearningJournal::save() const
{
    QJsonArray arr;
    for (const auto &e : m_entries)
    {
        arr.append(QJsonObject{
            {QStringLiteral("timestamp"), e.timestamp},
            {QStringLiteral("category"), e.category},
            {QStringLiteral("symptom"), e.symptom},
            {QStringLiteral("fixTier"), e.fixTier},
            {QStringLiteral("fixApplied"), e.fixApplied},
            {QStringLiteral("resolved"), e.resolved},
            {QStringLiteral("styleId"), e.styleId},
            {QStringLiteral("generatorId"), e.generatorId}
        });
    }
    const QJsonObject root{
        {QStringLiteral("schemaVersion"), 1},
        {QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {QStringLiteral("entries"), arr}
    };

    QDir{}.mkpath(QFileInfo(m_filePath).absolutePath());
    QSaveFile f(m_filePath);
    if (!f.open(QIODevice::WriteOnly))
    {
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return f.commit();
}

void World3dLearningJournal::recordAttempt(const QString &category,
                                           const QString &symptom,
                                           int fixTier,
                                           const QString &fixApplied,
                                           bool resolved,
                                           const QString &styleId,
                                           const QString &generatorId)
{
    Entry e;
    e.timestamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    e.category = category.trimmed().isEmpty() ? classifyFailure(symptom) : category.trimmed();
    e.symptom = symptom.trimmed().left(320);
    e.fixTier = qBound(1, fixTier, 3);
    e.fixApplied = fixApplied.trimmed().left(400);
    e.resolved = resolved;
    e.styleId = styleId.trimmed();
    e.generatorId = generatorId.trimmed();
    m_entries << e;

    // Keep the most recent 250 entries so prompts stay lean and fast
    while (m_entries.size() > 250)
    {
        m_entries.removeFirst();
    }
    save();
}

QString World3dLearningJournal::classifyFailure(const QString &reason)
{
    const QString low = reason.toLower();
    if (low.contains(QLatin1String("policy")) || low.contains(QLatin1String("reject"))
        || low.contains(QLatin1String("safety")) || low.contains(QLatin1String("refus")))
    {
        return QStringLiteral("policy_rejection");
    }
    if (low.contains(QLatin1String("hand")) || low.contains(QLatin1String("finger"))
        || low.contains(QLatin1String("face")) || low.contains(QLatin1String("limb"))
        || low.contains(QLatin1String("anatomy")) || low.contains(QLatin1String("extra person"))
        || low.contains(QLatin1String("clone")) || low.contains(QLatin1String("wrong person"))
        || low.contains(QLatin1String("wrong gender")) || low.contains(QLatin1String("morph")))
    {
        return QStringLiteral("anatomy_or_identity");
    }
    if (low.contains(QLatin1String("missing character")) || low.contains(QLatin1String("empty wall"))
        || low.contains(QLatin1String("empty space")) || low.contains(QLatin1String("empty room"))
        || low.contains(QLatin1String("missing prop")) || low.contains(QLatin1String("missing chair"))
        || low.contains(QLatin1String("action not performed")) || low.contains(QLatin1String("never pulls")))
    {
        return QStringLiteral("staging_or_action_missing");
    }
    if (low.contains(QLatin1String("freeze")) || low.contains(QLatin1String("static"))
        || low.contains(QLatin1String("still image")) || low.contains(QLatin1String("no motion")))
    {
        return QStringLiteral("motion_freeze");
    }
    if (low.contains(QLatin1String("fight")) || low.contains(QLatin1String("combat"))
        || low.contains(QLatin1String("complex")) || low.contains(QLatin1String("blur"))
        || low.contains(QLatin1String("chaos")))
    {
        return QStringLiteral("action_complexity");
    }
    if (low.contains(QLatin1String("text")) || low.contains(QLatin1String("subtitle"))
        || low.contains(QLatin1String("watermark")) || low.contains(QLatin1String("caption"))
        || low.contains(QLatin1String("stale screen")) || low.contains(QLatin1String("spoiler")))
    {
        return QStringLiteral("text_artifact");
    }
    if (low.contains(QLatin1String("outfit")) || low.contains(QLatin1String("shoe"))
        || low.contains(QLatin1String("wardrobe")) || low.contains(QLatin1String("style"))
        || low.contains(QLatin1String("lighting")) || low.contains(QLatin1String("wrong room"))
        || low.contains(QLatin1String("set drift")))
    {
        return QStringLiteral("continuity_or_style_drift");
    }
    if (low.contains(QLatin1String("frame")) || low.contains(QLatin1String("crop"))
        || low.contains(QLatin1String("camera")) || low.contains(QLatin1String("cut")))
    {
        return QStringLiteral("framing_or_continuity");
    }
    return QStringLiteral("general_generation_failure");
}

QString World3dLearningJournal::buildPromptGuidance(const QString &categoryFilter,
                                                    const QString &styleId,
                                                    int maxEntries) const
{
    if (m_entries.isEmpty())
    {
        return {};
    }

    QList<const Entry *> prioritized;
    // Pass 1: Matching category + resolved fixes (newest first)
    for (int i = m_entries.size() - 1; i >= 0 && prioritized.size() < maxEntries; --i)
    {
        const auto &e = m_entries[i];
        const bool catMatch = categoryFilter.isEmpty() || e.category == categoryFilter;
        const bool styleMatch = styleId.isEmpty() || e.styleId.isEmpty() || e.styleId == styleId;
        if (catMatch && styleMatch && e.resolved)
        {
            prioritized << &e;
        }
    }
    // Pass 2: Matching category unresolved attempts (so CLI avoids repeating dead ends)
    for (int i = m_entries.size() - 1; i >= 0 && prioritized.size() < maxEntries; --i)
    {
        const auto &e = m_entries[i];
        const bool catMatch = categoryFilter.isEmpty() || e.category == categoryFilter;
        if (catMatch && !e.resolved && !prioritized.contains(&e))
        {
            prioritized << &e;
        }
    }
    // Pass 3: Recent resolved fixes from any category
    for (int i = m_entries.size() - 1; i >= 0 && prioritized.size() < maxEntries; --i)
    {
        const auto &e = m_entries[i];
        if (e.resolved && !prioritized.contains(&e))
        {
            prioritized << &e;
        }
    }

    if (prioritized.isEmpty())
    {
        return {};
    }

    QStringList lines;
    lines << QStringLiteral("LEARNING JOURNAL FROM PREVIOUS CLIPS (apply what worked, avoid what failed):");
    for (const Entry *e : prioritized)
    {
        const QString status = e->resolved ? QStringLiteral("WORKED") : QStringLiteral("FAILED");
        lines << QStringLiteral("- [%1 | %2 | Tier %3] Issue: %4 -> Fix: %5")
                     .arg(status, e->category)
                     .arg(e->fixTier)
                     .arg(e->symptom, e->fixApplied);
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace World3d
