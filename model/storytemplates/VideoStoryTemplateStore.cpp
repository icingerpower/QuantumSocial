#include "VideoStoryTemplateStore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>

namespace StoryTemplates
{

namespace
{

QString slugifyName(const QString &raw)
{
    QString out;
    out.reserve(40);
    bool lastDash = false;
    for (const QChar ch : raw.toLower())
    {
        if (ch.isLetterOrNumber())
        {
            out.append(ch);
            lastDash = false;
        }
        else if (!lastDash && !out.isEmpty())
        {
            out.append(QLatin1Char('-'));
            lastDash = true;
        }
        if (out.size() >= 32)
        {
            break;
        }
    }
    while (out.endsWith(QLatin1Char('-')))
    {
        out.chop(1);
    }
    return out.isEmpty() ? QStringLiteral("template") : out;
}

} // namespace

VideoStoryTemplateStore::VideoStoryTemplateStore(const QString &workingDir, QObject *parent)
    : QObject(parent)
    , m_workingDir(workingDir)
{
}

QDir VideoStoryTemplateStore::rootDir() const
{
    return QDir(QDir(m_workingDir).absoluteFilePath(QStringLiteral("video_story_templates")));
}

QDir VideoStoryTemplateStore::templateDir(const QString &templateId) const
{
    return QDir(rootDir().absoluteFilePath(templateId));
}

QString VideoStoryTemplateStore::templateJsonPath(const QString &templateId) const
{
    return templateDir(templateId).absoluteFilePath(QStringLiteral("template.json"));
}

QString VideoStoryTemplateStore::resolveAssetPath(const QString &templateId, const QString &relPath) const
{
    if (relPath.trimmed().isEmpty())
    {
        return {};
    }
    const QFileInfo fi(relPath);
    if (fi.isAbsolute())
    {
        return fi.absoluteFilePath();
    }
    return templateDir(templateId).absoluteFilePath(relPath);
}

QString VideoStoryTemplateStore::createTemplateId(const QString &baseName) const
{
    const QString slug = slugifyName(baseName);
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString shortUid = QUuid::createUuid().toString(QUuid::Id128).left(6);
    return QStringLiteral("%1-%2-%3").arg(slug, stamp, shortUid);
}

QList<TemplateSummary> VideoStoryTemplateStore::listTemplates() const
{
    QList<TemplateSummary> out;
    const QDir root = rootDir();
    if (!root.exists())
    {
        return out;
    }

    const QFileInfoList entries = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries)
    {
        const QString jsonPath = QDir(entry.absoluteFilePath()).absoluteFilePath(QStringLiteral("template.json"));
        QFile f(jsonPath);
        if (!f.open(QIODevice::ReadOnly))
        {
            continue;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject())
        {
            continue;
        }
        const QJsonObject obj = doc.object();
        TemplateSummary s;
        s.id = obj.value(QStringLiteral("id")).toString(entry.fileName());
        s.name = obj.value(QStringLiteral("name")).toString(s.id);
        s.updatedAtIso = obj.value(QStringLiteral("updatedAtIso")).toString(
            obj.value(QStringLiteral("createdAtIso")).toString());
        s.durationSec = obj.value(QStringLiteral("durationSec")).toDouble();
        s.sourceVideoPath = obj.value(QStringLiteral("sourceVideoPath")).toString();
        s.inputMode = obj.value(QStringLiteral("inputMode")).toString().trimmed();
        if (s.inputMode.isEmpty())
        {
            s.inputMode = s.sourceVideoPath.trimmed().isEmpty()
                ? QStringLiteral("subtitles_only")
                : QStringLiteral("video");
        }
        const QJsonArray scenesArr = obj.value(QStringLiteral("scenes")).toArray();
        s.sceneCount = scenesArr.size();
        for (const auto &v : scenesArr)
        {
            s.subsceneCount += v.toObject().value(QStringLiteral("subscenes")).toArray().size();
        }
        out.append(s);
    }

    std::sort(out.begin(), out.end(), [](const TemplateSummary &a, const TemplateSummary &b) {
        if (a.updatedAtIso != b.updatedAtIso)
        {
            return a.updatedAtIso > b.updatedAtIso;
        }
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    return out;
}

bool VideoStoryTemplateStore::loadTemplate(const QString &templateId,
                                           VideoStoryTemplate *outTemplate,
                                           QString *outError) const
{
    if (templateId.trimmed().isEmpty() || !outTemplate)
    {
        if (outError) *outError = tr("Invalid template identifier.");
        return false;
    }
    const QString path = templateJsonPath(templateId);
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
    {
        if (outError) *outError = tr("Could not open template '%1': %2").arg(path, f.errorString());
        return false;
    }
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject())
    {
        if (outError) *outError = tr("Invalid template JSON: %1").arg(parseErr.errorString());
        return false;
    }
    *outTemplate = VideoStoryTemplate::fromJson(doc.object());
    if (outTemplate->id.isEmpty())
    {
        outTemplate->id = templateId;
    }
    return true;
}

bool VideoStoryTemplateStore::saveTemplate(VideoStoryTemplate &tpl, QString *outError)
{
    if (tpl.id.trimmed().isEmpty())
    {
        QString base = tpl.name.trimmed();
        if (base.isEmpty() && !tpl.sourceVideoPath.trimmed().isEmpty())
        {
            base = QFileInfo(tpl.sourceVideoPath).completeBaseName();
        }
        if (base.isEmpty())
        {
            base = QStringLiteral("subtitles");
        }
        tpl.id = createTemplateId(base);
    }
    const QString nowIso = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    if (tpl.createdAtIso.isEmpty())
    {
        tpl.createdAtIso = nowIso;
    }
    tpl.updatedAtIso = nowIso;

    const QDir dir = templateDir(tpl.id);
    if (!QDir().mkpath(dir.absolutePath()))
    {
        if (outError) *outError = tr("Could not create template folder '%1'.").arg(dir.absolutePath());
        return false;
    }

    QSaveFile out(templateJsonPath(tpl.id));
    if (!out.open(QIODevice::WriteOnly))
    {
        if (outError) *outError = tr("Could not write template file: %1").arg(out.errorString());
        return false;
    }
    const QByteArray json = QJsonDocument(tpl.toJson()).toJson(QJsonDocument::Indented);
    if (out.write(json) != json.size() || !out.commit())
    {
        if (outError) *outError = tr("Could not commit template file: %1").arg(out.errorString());
        return false;
    }

    emit templateSaved(tpl.id);
    emit templatesChanged();
    return true;
}

bool VideoStoryTemplateStore::deleteTemplate(const QString &templateId, QString *outError)
{
    if (templateId.trimmed().isEmpty())
    {
        return false;
    }
    QDir dir = templateDir(templateId);
    if (dir.exists() && !dir.removeRecursively())
    {
        if (outError) *outError = tr("Could not delete template folder '%1'.").arg(dir.absolutePath());
        return false;
    }
    emit templateDeleted(templateId);
    emit templatesChanged();
    return true;
}

QString VideoStoryTemplateStore::importSrtFile(const QString &templateId,
                                               const QString &sourceSrtPath,
                                               QString *outError) const
{
    if (templateId.trimmed().isEmpty() || sourceSrtPath.trimmed().isEmpty())
    {
        if (outError) *outError = tr("Missing template ID or SRT path.");
        return {};
    }
    const QDir dir = templateDir(templateId);
    if (!QDir().mkpath(dir.absolutePath()))
    {
        if (outError) *outError = tr("Could not create template folder.");
        return {};
    }
    const QString relName = QStringLiteral("transcript.srt");
    const QString dstPath = dir.absoluteFilePath(relName);
    if (QFileInfo(sourceSrtPath).canonicalFilePath() == QFileInfo(dstPath).canonicalFilePath()
        && !QFileInfo(dstPath).canonicalFilePath().isEmpty())
    {
        return relName;
    }
    QFile in(sourceSrtPath);
    if (!in.open(QIODevice::ReadOnly))
    {
        if (outError) *outError = tr("Could not read SRT file: %1").arg(in.errorString());
        return {};
    }
    QSaveFile out(dstPath);
    if (!out.open(QIODevice::WriteOnly))
    {
        if (outError) *outError = tr("Could not write SRT copy: %1").arg(out.errorString());
        return {};
    }
    const QByteArray bytes = in.readAll();
    if (out.write(bytes) != bytes.size() || !out.commit())
    {
        if (outError) *outError = tr("Could not commit SRT copy: %1").arg(out.errorString());
        return {};
    }
    return relName;
}

QString VideoStoryTemplateStore::saveSrtContent(const QString &templateId,
                                                const QString &srtContent,
                                                QString *outError) const
{
    if (templateId.trimmed().isEmpty() || srtContent.trimmed().isEmpty())
    {
        if (outError) *outError = tr("Missing template ID or subtitle content.");
        return {};
    }
    const QDir dir = templateDir(templateId);
    if (!QDir().mkpath(dir.absolutePath()))
    {
        if (outError) *outError = tr("Could not create template folder.");
        return {};
    }
    const QString relName = QStringLiteral("transcript.srt");
    const QString dstPath = dir.absoluteFilePath(relName);
    QSaveFile out(dstPath);
    if (!out.open(QIODevice::WriteOnly))
    {
        if (outError) *outError = tr("Could not write SRT file: %1").arg(out.errorString());
        return {};
    }
    const QByteArray bytes = srtContent.toUtf8();
    if (out.write(bytes) != bytes.size() || !out.commit())
    {
        if (outError) *outError = tr("Could not commit SRT file: %1").arg(out.errorString());
        return {};
    }
    return relName;
}

} // namespace StoryTemplates
