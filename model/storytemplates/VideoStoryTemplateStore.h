#ifndef VIDEOSTORYTEMPLATESTORE_H
#define VIDEOSTORYTEMPLATESTORE_H

#include "VideoStoryTemplate.h"

#include <QDir>
#include <QList>
#include <QObject>
#include <QString>

namespace StoryTemplates
{

struct TemplateSummary
{
    QString id;
    QString name;
    QString updatedAtIso;
    double durationSec = 0.0;
    int sceneCount = 0;
    int subsceneCount = 0;
    QString sourceVideoPath;
    QString inputMode; // "video" | "subtitles_only"
};

// Persistent workspace store for Video Story Templates under
// <workingDir>/video_story_templates/<templateId>/.
// Ready for Phase 2 consumption from PaneGeneration.
class VideoStoryTemplateStore : public QObject
{
    Q_OBJECT

public:
    explicit VideoStoryTemplateStore(const QString &workingDir, QObject *parent = nullptr);

    QDir rootDir() const;
    QDir templateDir(const QString &templateId) const;
    QString templateJsonPath(const QString &templateId) const;
    QString resolveAssetPath(const QString &templateId, const QString &relPath) const;

    // Generates a clean filesystem-safe unique template ID based on video filename.
    QString createTemplateId(const QString &baseName) const;

    // Lists all valid saved templates sorted by updatedAtIso descending.
    QList<TemplateSummary> listTemplates() const;

    bool loadTemplate(const QString &templateId,
                      VideoStoryTemplate *outTemplate,
                      QString *outError = nullptr) const;
    bool saveTemplate(VideoStoryTemplate &tpl, QString *outError = nullptr);
    bool deleteTemplate(const QString &templateId, QString *outError = nullptr);

    // Copies an external .srt file into the template directory as "transcript.srt"
    // and returns the relative path ("transcript.srt") on success.
    QString importSrtFile(const QString &templateId,
                          const QString &sourceSrtPath,
                          QString *outError = nullptr) const;

    // Writes raw SRT/VTT text into the template directory as "transcript.srt"
    // and returns the relative path ("transcript.srt") on success.
    QString saveSrtContent(const QString &templateId,
                           const QString &srtContent,
                           QString *outError = nullptr) const;

signals:
    void templatesChanged();
    void templateSaved(const QString &templateId);
    void templateDeleted(const QString &templateId);

private:
    QString m_workingDir;
};

} // namespace StoryTemplates

#endif // VIDEOSTORYTEMPLATESTORE_H
