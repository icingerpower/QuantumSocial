#ifndef VIDEOSTORYTEMPLATE_H
#define VIDEOSTORYTEMPLATE_H

#include "SrtParser.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace StoryTemplates
{

struct StoryTemplateSubscene
{
    QString id;              // e.g. "S01.1"
    double startSec = 0.0;
    double endSec = 0.0;

    // Spoken text heard during this camera shot.
    QString transcript;

    // Core creative / structural labels (canonical presets + free-text detail).
    QString emotionalGoal;       // e.g. "Curiosity", "Tension", "Awe / Admiration"
    QString emotionalGoalNote;   // Why/how this subscene delivers that emotional beat
    QString speechKind;          // e.g. "On-camera dialogue", "Voice-over / Narration", "Silent / Music only"
    QString speaker;             // e.g. "Speaker A", "Protagonist", "Narrator"
    QString speechTone;          // e.g. "urgent whisper", "calm confidence"
    QString sceneKind;           // e.g. "Hook", "Conflict / Confrontation", "Transformation / Reveal"
    QString actionSummary;       // Brief concrete description of what happens visually
    QString viewKind;            // e.g. "Close-Up (CU)", "Medium Shot (MS)", "Wide / Establishing (WS)"
    QString cameraMotion;        // e.g. "Static", "Handheld", "Push-in / Zoom"

    // Phase-2 readiness (for PaneGeneration strategies: swap faces/background or emotional-skeleton rewrite).
    QString subjectsDescription;   // Who/what is on screen: faces, poses, clothing, expressions
    QString backgroundDescription; // Setting, environment, lighting, color palette

    // Paths relative to the template directory (portable across machines/workspaces).
    QString clipRelPath;       // e.g. "clips/S01_01.mp4"
    QString startFrameRelPath; // e.g. "frames/S01_01_start.jpg"
    QString midFrameRelPath;   // e.g. "frames/S01_01_mid.jpg"
    QString endFrameRelPath;   // e.g. "frames/S01_01_end.jpg"

    double durationSec() const { return qMax(0.0, endSec - startSec); }

    QJsonObject toJson() const;
    static StoryTemplateSubscene fromJson(const QJsonObject &obj);
};

struct StoryTemplateScene
{
    QString id;              // e.g. "S01"
    QString title;           // Short scene beat label
    double startSec = 0.0;
    double endSec = 0.0;

    // Combined phrase spanning all camera-cut subscenes in this scene.
    QString phraseTranscript;
    QString emotionalGoal;
    QString emotionalGoalNote;
    QString sceneKind;
    QString clipRelPath;     // Optional merged/sliced full-scene clip relative path

    QList<StoryTemplateSubscene> subscenes;

    double durationSec() const { return qMax(0.0, endSec - startSec); }

    QJsonObject toJson() const;
    static StoryTemplateScene fromJson(const QJsonObject &obj);
};

struct VideoStoryTemplate
{
    int schemaVersion = 1;
    QString id;
    QString name;
    QString createdAtIso;
    QString updatedAtIso;

    QString sourceVideoPath;
    double durationSec = 0.0;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    bool hasAudio = false;

    QString language;
    QString extractorCli;
    QString srtRelPath;          // Relative path inside template dir if SRT was imported/saved
    QString transcriptSource;    // "srt" | "whisper" | "cli" | "manual" | ""
    QString overallSummary;
    QString emotionalArcSummary;

    QList<SrtCue> transcriptCues;
    QList<StoryTemplateScene> scenes;

    // Canonical controlled-vocabulary presets (first option chosen by user).
    static QStringList emotionalGoalPresets();
    static QStringList speechKindPresets();
    static QStringList sceneKindPresets();
    static QStringList viewKindPresets();
    static QStringList cameraMotionPresets();

    // Normalized matching against presets (keeps custom text if no preset matches).
    static QString normalizePreset(const QString &value, const QStringList &presets);

    // Recomputes IDs (S01 / S01.1), scene time spans, and scene phrase transcripts.
    void reindexAndSyncBounds(bool refreshScenePhrases = false);

    // Maps transcriptCues onto every subscene and refreshes scene phraseTranscripts.
    void applyTranscriptCues(const QList<SrtCue> &cues, const QString &sourceTag);

    // Total subscene count across all scenes.
    int totalSubsceneCount() const;

    // Structural editing operations (fast, pure in-memory, undo-friendly).
    // Returns true if the template changed; sets outNewSceneIdx/outNewSubIdx to the resulting focus item.
    bool mergeSubsceneWithPrevious(int sceneIdx, int subIdx,
                                   int *outNewSceneIdx = nullptr, int *outNewSubIdx = nullptr);
    bool splitSubsceneAt(int sceneIdx, int subIdx, double splitTimeSec,
                         int *outNewSceneIdx = nullptr, int *outNewSubIdx = nullptr);
    bool promoteSubsceneToNewScene(int sceneIdx, int subIdx,
                                   int *outNewSceneIdx = nullptr, int *outNewSubIdx = nullptr);
    bool joinSubsceneWithPreviousScene(int sceneIdx, int subIdx,
                                       int *outNewSceneIdx = nullptr, int *outNewSubIdx = nullptr);
    bool deleteSubscene(int sceneIdx, int subIdx,
                        int *outNewSceneIdx = nullptr, int *outNewSubIdx = nullptr);

    QJsonObject toJson() const;
    static VideoStoryTemplate fromJson(const QJsonObject &obj);
};

} // namespace StoryTemplates

#endif // VIDEOSTORYTEMPLATE_H
