#include "VideoStoryExtractor.h"

#include "AbstractCli.h"
#include "model/videogen/VideoClipProcessing.h"

#include <QCoro/QCoroTimer>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace StoryTemplates
{

namespace
{

bool endsSentencePunctuation(const QString &text)
{
    const QString t = text.trimmed();
    if (t.isEmpty())
    {
        return false;
    }
    const QChar last = t.back();
    return last == QLatin1Char('.') || last == QLatin1Char('!') || last == QLatin1Char('?')
        || last == QChar(0x2026); // ellipsis
}

QString readAndRemoveReplyFile(const QString &workingDir,
                               const AbstractCli *cli,
                               const QString &fileName)
{
    QStringList searchDirs{workingDir};
    if (cli)
    {
        searchDirs.append(cli->outputFallbackDirs());
    }
    for (const QString &dirPath : searchDirs)
    {
        const QString fullPath = QDir(dirPath).absoluteFilePath(fileName);
        QFile f(fullPath);
        if (f.exists() && f.open(QIODevice::ReadOnly))
        {
            const QString content = QString::fromUtf8(f.readAll());
            f.close();
            QFile::remove(fullPath);
            if (!content.trimmed().isEmpty())
            {
                return content;
            }
        }
    }
    return {};
}

// Deterministic fallback grouping when CLI is unavailable or fails:
// groups consecutive shots into the same scene if the previous shot's transcript
// appears to continue mid-sentence (no terminal punctuation) and the next shot has speech,
// or if consecutive shots are both silent.
void buildFallbackScenes(VideoStoryTemplate &tpl,
                         const QList<QPair<double, double>> &shots,
                         const QList<QStringList> &shotFrames)
{
    tpl.scenes.clear();
    if (shots.isEmpty())
    {
        return;
    }

    for (int i = 0; i < shots.size(); ++i)
    {
        StoryTemplateSubscene sub;
        sub.startSec = shots[i].first;
        sub.endSec = shots[i].second;
        if (!tpl.transcriptCues.isEmpty())
        {
            sub.transcript = SrtParser::transcriptForRange(tpl.transcriptCues, sub.startSec, sub.endSec);
        }
        sub.speechKind = sub.transcript.isEmpty()
            ? QStringLiteral("Silent / Music only")
            : QStringLiteral("On-camera dialogue");
        sub.emotionalGoal = (i == 0) ? QStringLiteral("Curiosity") : QStringLiteral("Neutral / Transition");
        sub.sceneKind = (i == 0) ? QStringLiteral("Hook") : QStringLiteral("Setup / Context");
        sub.viewKind = QStringLiteral("Medium Shot (MS)");
        sub.cameraMotion = QStringLiteral("Static");

        if (i < shotFrames.size())
        {
            const QStringList &fr = shotFrames[i];
            if (fr.size() >= 1) sub.startFrameRelPath = fr[0];
            if (fr.size() >= 2) sub.midFrameRelPath = fr[1];
            if (fr.size() >= 3) sub.endFrameRelPath = fr[2];
        }

        bool continuePrevScene = false;
        if (!tpl.scenes.isEmpty())
        {
            const auto &prevSub = tpl.scenes.last().subscenes.last();
            const bool prevHasSpeech = !prevSub.transcript.trimmed().isEmpty();
            const bool currHasSpeech = !sub.transcript.trimmed().isEmpty();
            if (prevHasSpeech && currHasSpeech && !endsSentencePunctuation(prevSub.transcript))
            {
                continuePrevScene = true;
            }
            else if (!prevHasSpeech && !currHasSpeech && !tpl.transcriptCues.isEmpty())
            {
                continuePrevScene = true;
            }
        }

        if (continuePrevScene)
        {
            tpl.scenes.last().subscenes.append(sub);
        }
        else
        {
            StoryTemplateScene sc;
            sc.subscenes.append(sub);
            tpl.scenes.append(sc);
        }
    }

    tpl.reindexAndSyncBounds(true);
}

void attachClosestFrames(VideoStoryTemplate &tpl,
                         const QList<QPair<double, double>> &candidateShots,
                         const QList<QStringList> &shotFrames)
{
    if (candidateShots.isEmpty() || shotFrames.isEmpty())
    {
        return;
    }
    for (StoryTemplateScene &sc : tpl.scenes)
    {
        for (StoryTemplateSubscene &sub : sc.subscenes)
        {
            if (!sub.midFrameRelPath.isEmpty())
            {
                continue;
            }
            const double subMid = 0.5 * (sub.startSec + sub.endSec);
            int bestIdx = -1;
            double bestDist = 1e9;
            for (int i = 0; i < candidateShots.size() && i < shotFrames.size(); ++i)
            {
                const double candMid = 0.5 * (candidateShots[i].first + candidateShots[i].second);
                const double dist = std::abs(candMid - subMid);
                if (dist < bestDist)
                {
                    bestDist = dist;
                    bestIdx = i;
                }
            }
            if (bestIdx >= 0)
            {
                const QStringList &fr = shotFrames[bestIdx];
                if (sub.startFrameRelPath.isEmpty() && fr.size() >= 1) sub.startFrameRelPath = fr[0];
                if (sub.midFrameRelPath.isEmpty() && fr.size() >= 2) sub.midFrameRelPath = fr[1];
                if (sub.endFrameRelPath.isEmpty() && fr.size() >= 3) sub.endFrameRelPath = fr[2];
                if (sub.midFrameRelPath.isEmpty() && !sub.startFrameRelPath.isEmpty())
                {
                    sub.midFrameRelPath = sub.startFrameRelPath;
                }
            }
        }
    }
}

void saveSrtToTemplate(const QString &templateDirPath, const QList<SrtCue> &cues)
{
    if (cues.isEmpty())
    {
        return;
    }
    const QString srtText = SrtParser::toSrt(cues);
    QSaveFile f(QDir(templateDirPath).absoluteFilePath(QStringLiteral("transcript.srt")));
    if (f.open(QIODevice::WriteOnly))
    {
        f.write(srtText.toUtf8());
        f.commit();
    }
}

} // namespace

VideoStoryExtractor::VideoStoryExtractor(VideoStoryTemplateStore *store, QObject *parent)
    : QObject(parent)
    , m_store(store)
{
}

void VideoStoryExtractor::cancel()
{
    m_cancelled = true;
}

QJsonObject VideoStoryExtractor::extractFirstJsonObject(const QString &rawText)
{
    QString text = rawText.trimmed();
    if (text.isEmpty())
    {
        return {};
    }

    // Direct parse fast path.
    {
        const QJsonDocument direct = QJsonDocument::fromJson(text.toUtf8());
        if (direct.isObject())
        {
            return direct.object();
        }
    }

    // Strip fenced ```json ... ``` blocks if present.
    const int fenceStart = text.indexOf(QStringLiteral("```"));
    if (fenceStart >= 0)
    {
        const int lineEnd = text.indexOf(QLatin1Char('\n'), fenceStart);
        if (lineEnd > fenceStart)
        {
            const int fenceEnd = text.lastIndexOf(QStringLiteral("```"));
            if (fenceEnd > lineEnd)
            {
                const QString inner = text.mid(lineEnd + 1, fenceEnd - lineEnd - 1).trimmed();
                const QJsonDocument doc = QJsonDocument::fromJson(inner.toUtf8());
                if (doc.isObject())
                {
                    return doc.object();
                }
            }
        }
    }

    // Brace-balanced scan for the first valid top-level JSON object.
    int start = text.indexOf(QLatin1Char('{'));
    while (start >= 0 && start < text.size())
    {
        int depth = 0;
        bool inString = false;
        bool escaped = false;
        for (int i = start; i < text.size(); ++i)
        {
            const QChar ch = text[i];
            if (escaped)
            {
                escaped = false;
                continue;
            }
            if (ch == QLatin1Char('\\') && inString)
            {
                escaped = true;
                continue;
            }
            if (ch == QLatin1Char('"'))
            {
                inString = !inString;
                continue;
            }
            if (inString)
            {
                continue;
            }
            if (ch == QLatin1Char('{'))
            {
                ++depth;
            }
            else if (ch == QLatin1Char('}'))
            {
                --depth;
                if (depth == 0)
                {
                    const QString candidate = text.mid(start, i - start + 1);
                    const QJsonDocument doc = QJsonDocument::fromJson(candidate.toUtf8());
                    if (doc.isObject())
                    {
                        return doc.object();
                    }
                    break;
                }
            }
        }
        start = text.indexOf(QLatin1Char('{'), start + 1);
    }

    return {};
}

bool VideoStoryExtractor::applyCliAnalysisJson(const QJsonObject &analysisObj,
                                               VideoStoryTemplate &inOutTemplate,
                                               bool *outAudioTranscribed,
                                               QString *outError)
{
    const QJsonArray scenesArr = analysisObj.value(QStringLiteral("scenes")).toArray();
    if (scenesArr.isEmpty())
    {
        if (outError)
        {
            *outError = QObject::tr("CLI response contained no scenes array.");
        }
        return false;
    }

    if (outAudioTranscribed)
    {
        *outAudioTranscribed = analysisObj.value(QStringLiteral("audioTranscribed")).toBool(true);
    }

    const QString lang = analysisObj.value(QStringLiteral("language")).toString().trimmed();
    if (!lang.isEmpty())
    {
        inOutTemplate.language = lang;
    }
    const QString summary = analysisObj.value(QStringLiteral("overallSummary")).toString().trimmed();
    if (!summary.isEmpty())
    {
        inOutTemplate.overallSummary = summary;
    }
    const QString arc = analysisObj.value(QStringLiteral("emotionalArcSummary")).toString().trimmed();
    if (!arc.isEmpty())
    {
        inOutTemplate.emotionalArcSummary = arc;
    }
    const QString need = VideoStoryTemplate::normalizeSocialNeedId(
        analysisObj.value(QStringLiteral("socialNeedId")).toString());
    if (!need.isEmpty())
    {
        inOutTemplate.socialNeedId = need;
    }
    const QString mech = VideoStoryTemplate::normalizeNarrativeMechanismId(
        analysisObj.value(QStringLiteral("narrativeMechanismId")).toString());
    if (!mech.isEmpty())
    {
        inOutTemplate.narrativeMechanismId = mech;
    }
    const QString hookMech = analysisObj.value(QStringLiteral("hookMechanic")).toString().trimmed();
    if (!hookMech.isEmpty())
    {
        inOutTemplate.hookMechanic = hookMech;
    }
    const QString escPat = analysisObj.value(QStringLiteral("escalationPattern")).toString().trimmed();
    if (!escPat.isEmpty())
    {
        inOutTemplate.escalationPattern = escPat;
    }
    const QString cliffPat = analysisObj.value(QStringLiteral("cliffhangerPattern")).toString().trimmed();
    if (!cliffPat.isEmpty())
    {
        inOutTemplate.cliffhangerPattern = cliffPat;
    }
    const int sugParts = analysisObj.value(QStringLiteral("suggestedPartCount")).toInt(0);
    if (sugParts >= 1)
    {
        inOutTemplate.suggestedPartCount = qBound(1, sugParts, 60);
    }
    if (analysisObj.contains(QStringLiteral("hasColdOpenPreview")))
    {
        inOutTemplate.hasColdOpenPreview = analysisObj.value(QStringLiteral("hasColdOpenPreview")).toBool(inOutTemplate.hasColdOpenPreview);
    }
    const QString coldPat = analysisObj.value(QStringLiteral("coldOpenPreviewPattern")).toString().trimmed();
    if (!coldPat.isEmpty())
    {
        inOutTemplate.coldOpenPreviewPattern = coldPat;
    }
    const QJsonArray candArr = analysisObj.value(QStringLiteral("intensePreviewCandidates")).toArray();
    if (!candArr.isEmpty())
    {
        inOutTemplate.intensePreviewCandidates.clear();
        for (const QJsonValue &cv : candArr)
        {
            const QString s = cv.toString().trimmed();
            if (!s.isEmpty()) inOutTemplate.intensePreviewCandidates.append(s);
        }
    }

    // Optional CLI-provided timed cues (used when no .srt / Whisper cues existed).
    if (inOutTemplate.transcriptCues.isEmpty())
    {
        QList<SrtCue> cliCues;
        const QJsonArray cueArr = analysisObj.value(QStringLiteral("transcriptCues")).toArray();
        for (int i = 0; i < cueArr.size(); ++i)
        {
            const QJsonObject co = cueArr[i].toObject();
            const QString txt = co.value(QStringLiteral("text")).toString().trimmed();
            if (txt.isEmpty())
            {
                continue;
            }
            SrtCue c;
            c.index = cliCues.size() + 1;
            c.startSec = qMax(0.0, co.value(QStringLiteral("startSec")).toDouble());
            c.endSec = qMax(c.startSec + 0.05, co.value(QStringLiteral("endSec")).toDouble());
            c.text = txt;
            cliCues.append(c);
        }
        if (!cliCues.isEmpty())
        {
            inOutTemplate.transcriptCues = cliCues;
            inOutTemplate.transcriptSource = QStringLiteral("cli");
        }
    }

    const auto emotionPresets = VideoStoryTemplate::emotionalGoalPresets();
    const auto speechPresets = VideoStoryTemplate::speechKindPresets();
    const auto scenePresets = VideoStoryTemplate::sceneKindPresets();
    const auto viewPresets = VideoStoryTemplate::viewKindPresets();
    const auto motionPresets = VideoStoryTemplate::cameraMotionPresets();

    const double maxDur = inOutTemplate.durationSec > 0.0 ? inOutTemplate.durationSec : 1e9;
    QList<StoryTemplateScene> parsedScenes;

    for (const QJsonValue &scVal : scenesArr)
    {
        if (!scVal.isObject())
        {
            continue;
        }
        const QJsonObject scObj = scVal.toObject();
        StoryTemplateScene sc;
        sc.title = scObj.value(QStringLiteral("title")).toString().trimmed();
        sc.partNumber = qMax(1, scObj.value(QStringLiteral("partNumber")).toInt(1));
        sc.phraseTranscript = scObj.value(QStringLiteral("phraseTranscript")).toString().trimmed();
        sc.emotionalGoal = VideoStoryTemplate::normalizePreset(
            scObj.value(QStringLiteral("emotionalGoal")).toString(), emotionPresets);
        sc.emotionalGoalNote = scObj.value(QStringLiteral("emotionalGoalNote")).toString().trimmed();
        sc.sceneKind = VideoStoryTemplate::normalizePreset(
            scObj.value(QStringLiteral("sceneKind")).toString(), scenePresets);

        const QJsonArray subArr = scObj.value(QStringLiteral("subscenes")).toArray();
        for (const QJsonValue &subVal : subArr)
        {
            if (!subVal.isObject())
            {
                continue;
            }
            const QJsonObject subObj = subVal.toObject();
            StoryTemplateSubscene sub;
            sub.startSec = qBound(0.0, subObj.value(QStringLiteral("startSec")).toDouble(), maxDur);
            sub.endSec = qBound(sub.startSec, subObj.value(QStringLiteral("endSec")).toDouble(), maxDur);
            if (sub.endSec <= sub.startSec + 0.02)
            {
                continue;
            }
            const QString normalizedSpeechKind = VideoStoryTemplate::normalizePreset(
                subObj.value(QStringLiteral("speechKind")).toString(), speechPresets);
            const bool explicitSilent = normalizedSpeechKind.compare(
                QStringLiteral("Silent / Music only"), Qt::CaseInsensitive) == 0;
            sub.transcript = subObj.value(QStringLiteral("transcript")).toString().trimmed();
            if (sub.transcript.isEmpty() && !explicitSilent && !inOutTemplate.transcriptCues.isEmpty())
            {
                sub.transcript = SrtParser::transcriptForRange(
                    inOutTemplate.transcriptCues, sub.startSec, sub.endSec);
            }
            sub.emotionalGoal = VideoStoryTemplate::normalizePreset(
                subObj.value(QStringLiteral("emotionalGoal")).toString(), emotionPresets);
            if (sub.emotionalGoal.isEmpty())
            {
                sub.emotionalGoal = sc.emotionalGoal.isEmpty()
                    ? QStringLiteral("Neutral / Transition")
                    : sc.emotionalGoal;
            }
            sub.emotionalGoalNote = subObj.value(QStringLiteral("emotionalGoalNote")).toString().trimmed();
            sub.speechKind = normalizedSpeechKind;
            if (sub.speechKind.isEmpty())
            {
                sub.speechKind = sub.transcript.isEmpty()
                    ? QStringLiteral("Silent / Music only")
                    : QStringLiteral("On-camera dialogue");
            }
            sub.speaker = subObj.value(QStringLiteral("speaker")).toString().trimmed();
            sub.speechTone = subObj.value(QStringLiteral("speechTone")).toString().trimmed();
            sub.sceneKind = VideoStoryTemplate::normalizePreset(
                subObj.value(QStringLiteral("sceneKind")).toString(), scenePresets);
            if (sub.sceneKind.isEmpty())
            {
                sub.sceneKind = sc.sceneKind.isEmpty() ? QStringLiteral("Setup / Context") : sc.sceneKind;
            }
            sub.actionSummary = subObj.value(QStringLiteral("actionSummary")).toString().trimmed();
            sub.viewKind = VideoStoryTemplate::normalizePreset(
                subObj.value(QStringLiteral("viewKind")).toString(), viewPresets);
            if (sub.viewKind.isEmpty())
            {
                sub.viewKind = QStringLiteral("Medium Shot (MS)");
            }
            sub.cameraMotion = VideoStoryTemplate::normalizePreset(
                subObj.value(QStringLiteral("cameraMotion")).toString(), motionPresets);
            if (sub.cameraMotion.isEmpty())
            {
                sub.cameraMotion = QStringLiteral("Static");
            }
            sub.subjectsDescription = subObj.value(QStringLiteral("subjectsDescription")).toString().trimmed();
            sub.backgroundDescription = subObj.value(QStringLiteral("backgroundDescription")).toString().trimmed();

            sc.subscenes.append(sub);
        }

        if (!sc.subscenes.isEmpty())
        {
            parsedScenes.append(sc);
        }
    }

    if (parsedScenes.isEmpty())
    {
        if (outError)
        {
            *outError = QObject::tr("CLI response contained no valid timed subscenes.");
        }
        return false;
    }

    // If CLI transcribed per-subscene text without returning transcriptCues, synthesize cues.
    if (inOutTemplate.transcriptCues.isEmpty())
    {
        QList<SrtCue> synth;
        for (const auto &sc : parsedScenes)
        {
            for (const auto &sub : sc.subscenes)
            {
                if (!sub.transcript.trimmed().isEmpty())
                {
                    SrtCue c;
                    c.index = synth.size() + 1;
                    c.startSec = sub.startSec;
                    c.endSec = sub.endSec;
                    c.text = sub.transcript.trimmed();
                    synth.append(c);
                }
            }
        }
        if (!synth.isEmpty())
        {
            inOutTemplate.transcriptCues = synth;
            inOutTemplate.transcriptSource = QStringLiteral("cli");
        }
    }

    inOutTemplate.scenes = parsedScenes;
    inOutTemplate.reindexAndSyncBounds(false);
    return true;
}

QCoro::Task<QList<SrtCue>> VideoStoryExtractor::_tryLocalWhisperTranscribe(
    const QString &audioPath, const QString &workDir)
{
    if (audioPath.isEmpty() || !QFileInfo::exists(audioPath))
    {
        co_return {};
    }

    const QString whisperExe = QStandardPaths::findExecutable(QStringLiteral("whisper"));
    if (!whisperExe.isEmpty())
    {
        emit progressChanged(38, tr("Transcribing audio with local Whisper CLI..."));
        QProcess proc;
        proc.setWorkingDirectory(workDir);
        proc.start(whisperExe, {
            audioPath,
            QStringLiteral("--model"), QStringLiteral("base"),
            QStringLiteral("--output_format"), QStringLiteral("srt"),
            QStringLiteral("--output_dir"), workDir
        });
        if (proc.waitForStarted(4000))
        {
            QElapsedTimer timer;
            timer.start();
            while (proc.state() != QProcess::NotRunning && timer.elapsed() < 300000)
            {
                if (m_cancelled)
                {
                    proc.kill();
                    proc.waitForFinished(1500);
                    co_return {};
                }
                co_await QCoro::sleepFor(std::chrono::milliseconds(150));
            }
            if (proc.state() == QProcess::NotRunning && proc.exitCode() == 0)
            {
                const QString srtOut = QDir(workDir).absoluteFilePath(
                    QFileInfo(audioPath).completeBaseName() + QStringLiteral(".srt"));
                if (QFileInfo::exists(srtOut))
                {
                    co_return SrtParser::parseFile(srtOut);
                }
            }
        }
    }

    // Try faster_whisper Python module if installed (fast check first).
    const QString pythonExe = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (!pythonExe.isEmpty())
    {
        QProcess probe;
        probe.start(pythonExe, {QStringLiteral("-c"), QStringLiteral("import faster_whisper")});
        if (probe.waitForFinished(3000) && probe.exitCode() == 0)
        {
            emit progressChanged(38, tr("Transcribing audio with local faster-whisper..."));
            const QString outJson = QDir(workDir).absoluteFilePath(QStringLiteral("whisper_cues.json"));
            const QString pyCode = QStringLiteral(
                "import json, sys\n"
                "from faster_whisper import WhisperModel\n"
                "model = WhisperModel('base', device='cpu', compute_type='int8')\n"
                "segments, info = model.transcribe(sys.argv[1])\n"
                "out = [{'startSec': float(s.start), 'endSec': float(s.end), 'text': s.text.strip()} "
                "for s in segments if s.text.strip()]\n"
                "with open(sys.argv[2], 'w', encoding='utf-8') as f:\n"
                "    json.dump(out, f, ensure_ascii=False)\n");
            QProcess proc;
            proc.start(pythonExe, {QStringLiteral("-c"), pyCode, audioPath, outJson});
            if (proc.waitForStarted(4000))
            {
                QElapsedTimer timer;
                timer.start();
                while (proc.state() != QProcess::NotRunning && timer.elapsed() < 300000)
                {
                    if (m_cancelled)
                    {
                        proc.kill();
                        proc.waitForFinished(1500);
                        co_return {};
                    }
                    co_await QCoro::sleepFor(std::chrono::milliseconds(150));
                }
                QFile f(outJson);
                if (proc.exitCode() == 0 && f.open(QIODevice::ReadOnly))
                {
                    const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
                    QList<SrtCue> cues;
                    for (int i = 0; i < arr.size(); ++i)
                    {
                        SrtCue c = SrtCue::fromJson(arr[i].toObject());
                        c.index = cues.size() + 1;
                        if (!c.text.isEmpty())
                        {
                            cues.append(c);
                        }
                    }
                    co_return cues;
                }
            }
        }
    }

    co_return {};
}

QString VideoStoryExtractor::_buildAnalysisPrompt(
    const VideoStoryTemplate &tpl,
    const QList<QPair<double, double>> &candidateShots,
    const QList<QStringList> &shotFrameRelPaths,
    const QString &audioRelPath,
    const QString &replyFileName) const
{
    QStringList shotsLines;
    for (int i = 0; i < candidateShots.size(); ++i)
    {
        const double s = candidateShots[i].first;
        const double e = candidateShots[i].second;
        const QString framesStr = (i < shotFrameRelPaths.size() && !shotFrameRelPaths[i].isEmpty())
            ? shotFrameRelPaths[i].join(QStringLiteral(", "))
            : QStringLiteral("(none)");
        const QString srtSlice = tpl.transcriptCues.isEmpty()
            ? QString{}
            : SrtParser::transcriptForRange(tpl.transcriptCues, s, e);
        QString line = QStringLiteral("  Shot %1: %2s - %3s (dur %4s) | frames: [%5]")
            .arg(i + 1)
            .arg(QString::number(s, 'f', 2),
                 QString::number(e, 'f', 2),
                 QString::number(qMax(0.0, e - s), 'f', 2),
                 framesStr);
        if (!srtSlice.isEmpty())
        {
            line += QStringLiteral(" | aligned_srt: \"%1\"").arg(srtSlice);
        }
        shotsLines << line;
    }

    QString transcriptBlock;
    if (!tpl.transcriptCues.isEmpty())
    {
        QStringList cueLines;
        for (const auto &c : tpl.transcriptCues)
        {
            cueLines << QStringLiteral("  [%1s - %2s] %3")
                .arg(QString::number(c.startSec, 'f', 2),
                     QString::number(c.endSec, 'f', 2),
                     c.text);
        }
        transcriptBlock = QStringLiteral(
            "Timed transcript already provided (source: %1):\n%2\n"
            "Use this transcript verbatim and align words accurately to each subscene.\n")
            .arg(tpl.transcriptSource, cueLines.join(QLatin1Char('\n')));
    }
    else if (tpl.hasAudio)
    {
        transcriptBlock = QStringLiteral(
            "No .srt subtitle file was imported. Audio track extracted at '%1' (and full source video is '%2').\n"
            "If your tools allow reading audio or video files, listen carefully and transcribe the speech accurately "
            "into 'transcriptCues' (with startSec/endSec) AND each subscene's 'transcript', setting \"audioTranscribed\": true.\n"
            "If your tools CANNOT hear audio, set \"audioTranscribed\": false, leave transcriptCues empty, "
            "and DO NOT invent or hallucinate spoken dialogue.\n")
            .arg(audioRelPath, tpl.sourceVideoPath);
    }
    else
    {
        transcriptBlock = QStringLiteral(
            "This video has no audio stream. Set \"audioTranscribed\": true and leave spoken transcripts empty "
            "(capture any burned-in on-screen text in actionSummary if relevant).\n");
    }

    return QStringLiteral(
        "You are a Video Story Structure & Directing Analyst extracting a reusable storytelling template from a video.\n"
        "Video metadata: duration=%1s, resolution=%2x%3, fps=%4, hasAudio=%5.\n"
        "Source video file: '%6'\n\n"
        "Candidate camera cuts detected by FFmpeg (chronological, contiguous):\n%7\n\n"
        "%8\n"
        "STRICT SEGMENTATION RULES:\n"
        "1. Every real CAMERA CHANGE creates a new subscene (or starts a new scene).\n"
        "2. Merge two adjacent candidate shots ONLY if FFmpeg fired on a false cut (e.g. a camera flash, whip blur, or "
        "single-frame glitch with NO actual camera angle or scene change).\n"
        "3. NEVER split a single continuous camera shot into multiple scenes or subscenes, even if the speaker delivers "
        "multiple phrases/sentences during that single unbroken shot — one continuous camera shot counts as ONE subscene.\n"
        "4. SCENE vs SUBSCENE RULE:\n"
        "   - Group consecutive camera-change subscenes into the SAME Scene when they continue the SAME spoken phrase / sentence "
        "(or consecutive silent visual cuts belonging to the same continuous beat/location).\n"
        "   - Start a NEW Scene when a camera change begins a NEW phrase / sentence (or a distinct new beat after silence).\n"
        "5. Keep timestamps contiguous from 0.00 to %1 without gaps or overlaps.\n"
        "6. Inspect the staged frame images (relative paths listed above) to classify every subscene accurately.\n\n"
        "CONTROLLED VOCABULARIES (prefer these exact canonical labels; use custom text only if none fit):\n"
        "- emotionalGoal: [%9]\n"
        "- speechKind: [%10]\n"
        "- sceneKind: [%11]\n"
        "- viewKind: [%12]\n"
        "- cameraMotion: [%13]\n\n"
        "Write ONE strict JSON object to '%14' (or output ONLY that JSON object as plain text):\n"
        "{\n"
        "  \"audioTranscribed\": true,\n"
        "  \"language\": \"English\",\n"
        "  \"overallSummary\": \"1-2 sentence story summary\",\n"
        "  \"emotionalArcSummary\": \"e.g. Shock -> Tension -> Discovery -> Triumph\",\n"
        "  \"transcriptCues\": [{\"startSec\": 0.0, \"endSec\": 2.1, \"text\": \"...\"}],\n"
        "  \"scenes\": [\n"
        "    {\n"
        "      \"title\": \"Short beat title\",\n"
        "      \"phraseTranscript\": \"Full combined spoken phrase across this scene's subscenes\",\n"
        "      \"emotionalGoal\": \"Curiosity\",\n"
        "      \"emotionalGoalNote\": \"Why this scene shifts viewer emotion\",\n"
        "      \"sceneKind\": \"Hook\",\n"
        "      \"subscenes\": [\n"
        "        {\n"
        "          \"startSec\": 0.0,\n"
        "          \"endSec\": 1.8,\n"
        "          \"transcript\": \"Exact spoken slice in this camera shot (empty if silent)\",\n"
        "          \"emotionalGoal\": \"Curiosity\",\n"
        "          \"emotionalGoalNote\": \"Specific emotional goal of this shot for the audience\",\n"
        "          \"speechKind\": \"On-camera dialogue\",\n"
        "          \"speaker\": \"Speaker A / Protagonist / Narrator\",\n"
        "          \"speechTone\": \"urgent, skeptical, excited, etc.\",\n"
        "          \"sceneKind\": \"Hook\",\n"
        "          \"actionSummary\": \"Concrete visual action happening in this shot\",\n"
        "          \"viewKind\": \"Close-Up (CU)\",\n"
        "          \"cameraMotion\": \"Handheld\",\n"
        "          \"subjectsDescription\": \"Who/what is visible: faces, expressions, clothing, pose (for future face/cast swap)\",\n"
        "          \"backgroundDescription\": \"Environment, props, lighting, palette (for future background swap)\"\n"
        "        }\n"
        "      ]\n"
        "    }\n"
        "  ]\n"
        "}\n")
        .arg(QString::number(tpl.durationSec, 'f', 2))
        .arg(tpl.width)
        .arg(tpl.height)
        .arg(QString::number(tpl.fps, 'f', 2),
             tpl.hasAudio ? QStringLiteral("true") : QStringLiteral("false"),
             tpl.sourceVideoPath,
             shotsLines.join(QLatin1Char('\n')),
             transcriptBlock,
             VideoStoryTemplate::emotionalGoalPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::speechKindPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::sceneKindPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::viewKindPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::cameraMotionPresets().join(QStringLiteral(", ")),
             replyFileName);
}

QStringList VideoStoryExtractor::validateAndRepairSubtitleTemplate(
    VideoStoryTemplate &inOutTemplate,
    const SubtitleTimelineAnalysis &analysis)
{
    QStringList issues;
    if (inOutTemplate.scenes.isEmpty())
    {
        issues << QStringLiteral("Template contains no scenes.");
        return issues;
    }

    const auto emotionPresets = VideoStoryTemplate::emotionalGoalPresets();
    const auto speechPresets = VideoStoryTemplate::speechKindPresets();
    const auto scenePresets = VideoStoryTemplate::sceneKindPresets();
    const auto viewPresets = VideoStoryTemplate::viewKindPresets();
    const auto motionPresets = VideoStoryTemplate::cameraMotionPresets();

    QList<StoryTemplateSubscene *> flatSubs;
    for (StoryTemplateScene &sc : inOutTemplate.scenes)
    {
        sc.emotionalGoal = VideoStoryTemplate::normalizePreset(sc.emotionalGoal, emotionPresets);
        sc.sceneKind = VideoStoryTemplate::normalizePreset(sc.sceneKind, scenePresets);
        for (StoryTemplateSubscene &sub : sc.subscenes)
        {
            QStringList leakedSfx;
            const QString cleanedSpoken = SrtParser::stripSfxTags(sub.transcript, &leakedSfx);
            sub.transcript = cleanedSpoken;
            if (!leakedSfx.isEmpty())
            {
                const QString sfxNote = leakedSfx.join(QLatin1Char(' '));
                if (!sub.actionSummary.contains(sfxNote, Qt::CaseInsensitive))
                {
                    sub.actionSummary = sub.actionSummary.trimmed().isEmpty()
                        ? sfxNote
                        : sub.actionSummary.trimmed() + QStringLiteral(" ") + sfxNote;
                }
            }

            sub.emotionalGoal = VideoStoryTemplate::normalizePreset(sub.emotionalGoal, emotionPresets);
            if (sub.emotionalGoal.isEmpty())
            {
                sub.emotionalGoal = sc.emotionalGoal.isEmpty()
                    ? QStringLiteral("Neutral / Transition")
                    : sc.emotionalGoal;
            }
            sub.speechKind = VideoStoryTemplate::normalizePreset(sub.speechKind, speechPresets);
            if (sub.transcript.isEmpty())
            {
                sub.speechKind = QStringLiteral("Silent / Music only");
                if (sub.speaker.trimmed().isEmpty())
                {
                    sub.speaker = QStringLiteral("None");
                }
                if (sub.speechTone.trimmed().isEmpty())
                {
                    sub.speechTone = QStringLiteral("Silent");
                }
            }
            else if (sub.speechKind.isEmpty()
                     || sub.speechKind.compare(QStringLiteral("Silent / Music only"), Qt::CaseInsensitive) == 0)
            {
                sub.speechKind = QStringLiteral("On-camera dialogue");
            }
            sub.sceneKind = VideoStoryTemplate::normalizePreset(sub.sceneKind, scenePresets);
            if (sub.sceneKind.isEmpty())
            {
                sub.sceneKind = sc.sceneKind.isEmpty() ? QStringLiteral("Setup / Context") : sc.sceneKind;
            }
            sub.viewKind = VideoStoryTemplate::normalizePreset(sub.viewKind, viewPresets);
            if (sub.viewKind.isEmpty())
            {
                sub.viewKind = QStringLiteral("Medium Shot (MS)");
            }
            sub.cameraMotion = VideoStoryTemplate::normalizePreset(sub.cameraMotion, motionPresets);
            if (sub.cameraMotion.isEmpty())
            {
                sub.cameraMotion = QStringLiteral("Static");
            }

            flatSubs.append(&sub);
        }
    }

    if (flatSubs.isEmpty())
    {
        issues << QStringLiteral("Template contains no subscenes.");
        return issues;
    }

    // Repair timeline contiguity cleanly from 0.00 to durationSec (no gaps/overlaps).
    const double targetDur = qMax(analysis.durationSec, inOutTemplate.durationSec);
    flatSubs.first()->startSec = 0.0;
    for (int i = 0; i + 1 < flatSubs.size(); ++i)
    {
        StoryTemplateSubscene *cur = flatSubs[i];
        StoryTemplateSubscene *nxt = flatSubs[i + 1];
        if (cur->endSec <= cur->startSec + 0.05)
        {
            cur->endSec = std::round((cur->startSec + 0.10) * 100.0) / 100.0;
        }
        if (std::abs(nxt->startSec - cur->endSec) > 0.005)
        {
            const double seam = (nxt->startSec < cur->endSec)
                ? std::round(0.5 * (cur->endSec + nxt->startSec) * 100.0) / 100.0
                : std::round(cur->endSec * 100.0) / 100.0;
            cur->endSec = qMax(cur->startSec + 0.05, seam);
            nxt->startSec = cur->endSec;
        }
    }
    StoryTemplateSubscene *last = flatSubs.last();
    last->endSec = std::round(qMax(targetDur, last->startSec + 0.10) * 100.0) / 100.0;

    inOutTemplate.durationSec = last->endSec;
    inOutTemplate.reindexAndSyncBounds(true);

    // Check 1: Word fidelity against source SPEECH events.
    QStringList srcWords;
    for (const SubtitleTimelineEvent &ev : analysis.events)
    {
        if (ev.kind == SubtitleEventKind::Speech)
        {
            srcWords.append(SrtParser::extractNormalizedWords(ev.spokenText));
        }
    }
    QStringList outWords;
    for (const StoryTemplateSubscene *sub : flatSubs)
    {
        outWords.append(SrtParser::extractNormalizedWords(sub->transcript));
    }
    if (srcWords.size() >= 6)
    {
        const int matched = SrtParser::longestCommonSubsequenceLength(srcWords, outWords);
        const double recall = double(matched) / double(srcWords.size());
        const double precision = outWords.isEmpty() ? 0.0 : double(matched) / double(outWords.size());
        if (recall < 0.85)
        {
            issues << QStringLiteral("Low spoken word recall (%1%): restore missing verbatim words from source SPEECH events.")
                          .arg(qRound(recall * 100.0));
        }
        if (precision < 0.82)
        {
            issues << QStringLiteral("Possible invented or duplicated spoken words (precision %1%): keep subscene transcripts strictly verbatim.")
                          .arg(qRound(precision * 100.0));
        }
    }

    // Check 2: Major silent visual beats (>= 1.8s) must not be swallowed into speech.
    for (const SubtitleTimelineEvent &ev : analysis.events)
    {
        if (ev.kind == SubtitleEventKind::Speech || ev.durationSec() < 1.80)
        {
            continue;
        }
        bool coveredBySilent = false;
        for (const StoryTemplateSubscene *sub : flatSubs)
        {
            if (!sub->transcript.isEmpty())
            {
                continue;
            }
            const double ov = qMin(sub->endSec, ev.endSec) - qMax(sub->startSec, ev.startSec);
            if (ov >= 0.50 * ev.durationSec())
            {
                coveredBySilent = true;
                break;
            }
        }
        if (!coveredBySilent)
        {
            issues << QStringLiteral("Missed silent visual beat E%1 [%2s-%3s]: create a dedicated Silent / Music only subscene with empty transcript.")
                          .arg(ev.id, 2, 10, QLatin1Char('0'))
                          .arg(QString::number(ev.startSec, 'f', 2),
                               QString::number(ev.endSec, 'f', 2));
        }
    }

    // Check 3: Detect merged multi-speaker subscenes.
    static const QRegularExpression multiDashRe(QStringLiteral(R"((?:^|\s)[-–—]\s+\S.*[-–—]\s+\S)"));
    for (const StoryTemplateSubscene *sub : flatSubs)
    {
        if (sub->speaker.contains(QLatin1Char('/'))
            || sub->speaker.contains(QStringLiteral(" and "), Qt::CaseInsensitive)
            || multiDashRe.match(sub->transcript).hasMatch())
        {
            issues << QStringLiteral("Merged speakers in subscene %1 (%2): split each speaker turn into its own subscene.")
                          .arg(sub->id, sub->speaker);
        }
    }

    return issues;
}

void VideoStoryExtractor::buildSubtitleFallbackScenes(
    VideoStoryTemplate &inOutTemplate,
    const SubtitleTimelineAnalysis &analysis)
{
    inOutTemplate.scenes.clear();
    if (analysis.utterances.isEmpty())
    {
        return;
    }

    // Group stitched utterances into dramatic scenes using major silence gaps,
    // explicit time/location jumps, and natural ~10s pacing breaks.
    int speakerToggle = 0;
    for (int i = 0; i < analysis.utterances.size(); ++i)
    {
        const SubtitleUtterance &u = analysis.utterances[i];
        StoryTemplateSubscene sub;
        sub.startSec = u.startSec;
        sub.endSec = u.endSec;

        if (u.kind == SubtitleEventKind::SilentGap || u.kind == SubtitleEventKind::SfxOnly)
        {
            sub.transcript.clear();
            sub.speechKind = QStringLiteral("Silent / Music only");
            sub.speaker = QStringLiteral("None");
            sub.speechTone = QStringLiteral("Silent");
            sub.emotionalGoal = (i == 0)
                ? QStringLiteral("Curiosity")
                : QStringLiteral("Suspense / Anticipation");
            sub.emotionalGoalNote = (u.kind == SubtitleEventKind::SfxOnly)
                ? QStringLiteral("Sound/stage beat shifts attention visually without dialogue.")
                : QStringLiteral("Wordless beat lets viewers absorb the reaction or visual transition.");
            sub.sceneKind = (i == 0) ? QStringLiteral("Hook") : QStringLiteral("Reaction");
            sub.viewKind = (u.kind == SubtitleEventKind::SfxOnly)
                ? QStringLiteral("Insert / Detail Shot")
                : QStringLiteral("Close-Up (CU)");
            sub.cameraMotion = (i == 0) ? QStringLiteral("Tracking / Follow") : QStringLiteral("Static");
            sub.actionSummary = !u.sfxTags.isEmpty()
                ? QStringLiteral("Inferred visual beat matching cue: %1").arg(u.sfxTags.join(QLatin1Char(' ')))
                : (u.hint.isEmpty() ? QStringLiteral("Inferred silent visual beat / reaction hold.") : u.hint);
        }
        else
        {
            if (u.flags.contains(QStringLiteral("EXPLICIT_SPEAKER_CHANGE")))
            {
                speakerToggle = (speakerToggle + 1) % 2;
            }
            sub.transcript = u.text;
            sub.speechKind = u.flags.contains(QStringLiteral("EXCLAMATION"))
                ? QStringLiteral("Reaction / Exclamation")
                : QStringLiteral("On-camera dialogue");
            sub.speaker = (speakerToggle == 0) ? QStringLiteral("Speaker A") : QStringLiteral("Speaker B");
            sub.speechTone = u.flags.contains(QStringLiteral("QUESTION"))
                ? QStringLiteral("questioning")
                : (u.flags.contains(QStringLiteral("EXCLAMATION")) ? QStringLiteral("emphatic") : QStringLiteral("conversational"));
            sub.emotionalGoal = (i <= 1) ? QStringLiteral("Curiosity") : QStringLiteral("Tension");
            sub.emotionalGoalNote = QStringLiteral("Deduced from subtitle pacing and dialogue structure (fallback without AI CLI).");
            sub.sceneKind = (i <= 1) ? QStringLiteral("Hook") : QStringLiteral("Setup / Context");
            sub.viewKind = u.flags.contains(QStringLiteral("EXPLICIT_SPEAKER_CHANGE"))
                ? QStringLiteral("Over-the-Shoulder (OTS)")
                : QStringLiteral("Medium Close-Up (MCU)");
            sub.cameraMotion = QStringLiteral("Static");
            sub.actionSummary = QStringLiteral("Archetypal dialogue delivery inferred from timed subtitles.");
            if (!u.sfxTags.isEmpty())
            {
                sub.actionSummary += QStringLiteral(" ") + u.sfxTags.join(QLatin1Char(' '));
            }
        }

        bool startNewScene = inOutTemplate.scenes.isEmpty();
        if (!startNewScene)
        {
            const StoryTemplateScene &curSc = inOutTemplate.scenes.last();
            const bool curHasSpeech = !curSc.phraseTranscript.trimmed().isEmpty()
                || std::any_of(curSc.subscenes.begin(), curSc.subscenes.end(),
                               [](const StoryTemplateSubscene &s) { return !s.transcript.trimmed().isEmpty(); });
            const bool prevWasMajorSilent = !curSc.subscenes.isEmpty()
                && curSc.subscenes.last().transcript.isEmpty()
                && curSc.subscenes.last().durationSec() >= 2.00;
            const bool currIsTimeJump = u.flags.contains(QStringLiteral("TIME_OR_SCENE_JUMP"));
            const double curSceneDur = curSc.subscenes.isEmpty()
                ? 0.0
                : (u.endSec - curSc.subscenes.first().startSec);

            if (u.kind == SubtitleEventKind::Speech && curHasSpeech && (prevWasMajorSilent || currIsTimeJump))
            {
                startNewScene = true;
            }
            else if (u.kind == SubtitleEventKind::Speech && curHasSpeech && curSceneDur >= 11.0
                     && curSc.subscenes.size() >= 2)
            {
                startNewScene = true;
            }
        }

        if (startNewScene)
        {
            StoryTemplateScene sc;
            sc.subscenes.append(sub);
            inOutTemplate.scenes.append(sc);
        }
        else
        {
            inOutTemplate.scenes.last().subscenes.append(sub);
        }
    }

    // Assign broad arc scene kinds across generated scenes.
    const int n = inOutTemplate.scenes.size();
    for (int sIdx = 0; sIdx < n; ++sIdx)
    {
        auto &sc = inOutTemplate.scenes[sIdx];
        if (sIdx == 0)
        {
            sc.title = QStringLiteral("Opening Hook");
            sc.sceneKind = QStringLiteral("Hook");
            sc.emotionalGoal = QStringLiteral("Curiosity");
        }
        else if (sIdx == n - 1 && n >= 2)
        {
            sc.title = QStringLiteral("Payoff / Closing");
            sc.sceneKind = QStringLiteral("Payoff / Resolution");
            sc.emotionalGoal = QStringLiteral("Satisfaction / Payoff");
        }
        else if (sIdx == n - 2 && n >= 4)
        {
            sc.title = QStringLiteral("Turning Point");
            sc.sceneKind = QStringLiteral("Transformation / Reveal");
            sc.emotionalGoal = QStringLiteral("Surprise / Twist");
        }
        else
        {
            sc.title = QStringLiteral("Story Beat %1").arg(sIdx + 1);
            sc.sceneKind = QStringLiteral("Conflict / Confrontation");
            sc.emotionalGoal = QStringLiteral("Tension");
        }
    }

    inOutTemplate.durationSec = analysis.durationSec;
    inOutTemplate.overallSummary = QStringLiteral("Subtitle-only structure extracted deterministically (no AI CLI).");
    inOutTemplate.emotionalArcSummary = QStringLiteral("Curiosity -> Tension -> Payoff");
    if (inOutTemplate.socialNeedId.isEmpty()) inOutTemplate.socialNeedId = QStringLiteral("significance");
    if (inOutTemplate.narrativeMechanismId.isEmpty()) inOutTemplate.narrativeMechanismId = QStringLiteral("status_reversal");
    inOutTemplate.suggestedPartCount = inOutTemplate.effectiveSuggestedPartCount();
    validateAndRepairSubtitleTemplate(inOutTemplate, analysis);
}

QString VideoStoryExtractor::_buildSubtitleStage1ArchitectPrompt(
    const SubtitleTimelineAnalysis &analysis,
    const QString &replyFileName,
    const QString &sourceContextHint,
    int suggestedPartCountHint) const
{
    QString contextBlock;
    if (!sourceContextHint.trimmed().isEmpty() || suggestedPartCountHint > 1)
    {
        contextBlock = QStringLiteral("\nSOURCE SERIES & EPISODE BOUNDARY CONTEXT (for structure & partNumber alignment only — NEVER copy proper names/brands):\n");
        if (!sourceContextHint.trimmed().isEmpty())
        {
            contextBlock += sourceContextHint.trimmed() + QStringLiteral("\n");
        }
        if (suggestedPartCountHint > 1)
        {
            contextBlock += QStringLiteral("Suggested multi-part split: %1 parts matching the source episode boundaries above.\n")
                                .arg(qBound(1, suggestedPartCountHint, 60));
        }
        contextBlock += QStringLiteral("\n");
    }

    return QStringLiteral(
        "You are a Senior Story Structure & Screenplay Analyst. Deduce the hidden dramatic & retention DNA from SUBTITLES ONLY "
        "(no video file is used, intentionally so we capture the transferable emotional & narrative architecture without copying visuals).\n\n"
        "%9%1\n\n"
        "Write ONE strict JSON object to '%2' (or output ONLY that JSON object as plain text, no markdown fences):\n"
        "{\n"
        "  \"language\": \"English\",\n"
        "  \"formatType\": \"multi-speaker micro-drama | direct-to-camera monologue | two-person twist skit | etc.\",\n"
        "  \"socialNeedId\": \"one of [%7]\",\n"
        "  \"narrativeMechanismId\": \"one of [%8]\",\n"
        "  \"suggestedPartCount\": 1,\n"
        "  \"hookMechanic\": \"Purely abstract description of how THIS source actually opens (e.g. character-defining micro-anecdote, highlight reel, ultimatum, confession, or mystery) — NEVER invent an ultimatum if the source opens differently, and NEVER include concrete source props/events (no 'stolen seat', 'missed birthdays', 'bracelet', 'courthouse', 'boarding pass')\",\n"
        "  \"escalationPattern\": \"Purely abstract cadence of how tension/costs escalate and hope/reversals emerge (strictly structural — NO concrete source objects, venues, or domestic events such as 'stolen seat', 'missed birthdays', 'given-away heirloom', 'courthouse oath', 'black card')\",\n"
        "  \"cliffhangerPattern\": \"Purely abstract description of how THIS source actually pivots between acts or ends parts (faithful to the source, with NO copied plot nouns, clock times like 'five o'clock', or props)\",\n"
        "  \"hasColdOpenPreview\": false,\n"
        "  \"coldOpenPreviewPattern\": \"If the video opens with a flash-forward slice of a later intense scene (or which later intense scene makes the best spoiler-free preview), describe the purely abstract structural formula without source plot nouns\",\n"
        "  \"intensePreviewCandidates\": [\"1-2 purely abstract structural climax/twist archetypes from later in this arc (no copied venues/props/professions) that make compelling flash-forward preview begins\"],\n"
        "  \"castRoles\": [\n"
        "    {\"role\": \"Protagonist\", \"traits\": \"archetypal role description without proper names\"}\n"
        "  ],\n"
        "  \"overallSummary\": \"1-2 sentence reusable narrative pattern summary\",\n"
        "  \"emotionalArcSummary\": \"Beat1 -> Beat2 -> Beat3 -> Payoff\",\n"
        "  \"silentBeatInterpretations\": [\n"
        "    {\"eventId\": \"E01\", \"startSec\": 0.0, \"endSec\": 2.4, \"visualPurpose\": \"concrete archetypal visual beat occurring during this silence/SFX\"}\n"
        "  ],\n"
        "  \"speakerAttribution\": [\n"
        "    {\"eventId\": \"E02\", \"speaker\": \"Protagonist\", \"speechKind\": \"On-camera dialogue\", \"tone\": \"tone\"}\n"
        "  ],\n"
        "  \"macroScenes\": [\n"
        "    {\n"
        "      \"sceneNumber\": 1,\n"
        "      \"partNumber\": 1,\n"
        "      \"title\": \"Short dramatic beat title\",\n"
        "      \"startSec\": 0.0,\n"
        "      \"endSec\": 12.3,\n"
        "      \"settingArchetype\": \"Archetypal setting & lighting mood (no copied proper names/brands/numbers)\",\n"
        "      \"emotionalGoal\": \"one of [%3]\",\n"
        "      \"emotionalGoalNote\": \"Psychological retention mechanism of why this beat works\",\n"
        "      \"sceneKind\": \"one of [%4]\",\n"
        "      \"includedEventIds\": [\"E01\", \"E02\"],\n"
        "      \"directorialNote\": \"How pacing, shot progression, and camera movement should escalate across this scene\"\n"
        "    }\n"
        "  ]\n"
        "}\n\n"
        "STRICT STAGE-1 RULES:\n"
        "1. Group choppy mid-sentence auto-caption fragments into the SAME macro scene.\n"
        "2. Attach short silent reaction/transition beats (<= 5s) INSIDE the dramatic scene they resolve, set up, or bridge — "
        "do NOT create empty standalone scenes with no dialogue unless a silent montage exceeds 6 seconds.\n"
        "3. Aim for cohesive dramatic scenes (~4-7 scenes for a 30-60s script, scaling naturally for longer pieces).\n"
        "4. For scripts >= 180s, set suggestedPartCount (~1 part per 75-110s) and assign partNumber (1..suggestedPartCount) so every unfinished part ends on an active point-of-no-return turning point; for scripts < 180s set suggestedPartCount=1.\n"
        "5. Account for EVERY timeline event E01..E%5 in strict order, covering 0.00 to %6s without gaps.\n"
        "6. Keep castRoles, settingArchetype, hookMechanic, escalationPattern, cliffhangerPattern, coldOpenPreviewPattern, intensePreviewCandidates, and emotionalGoalNote STRICTLY ARCHETYPAL & REUSABLE: "
        "NEVER copy proper names, cities, brands, dollar figures, clock times (like 'five o'clock'), or concrete source plot objects/incidents (like 'stolen seat', 'place card', 'missed birthdays', 'bracelet', 'given-away heirloom', 'courthouse oath', 'black card', or 'boarding pass'). "
        "Describe ONLY the transferable emotional & structural function (e.g., 'public status slight', 'appropriated personal token', 'forged authorization trap', 'hard remediation deadline') so any completely different story setting can adopt this DNA without leaking source tropes.\n")
        .arg(analysis.formatForPrompt(),
             replyFileName,
             VideoStoryTemplate::emotionalGoalPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::sceneKindPresets().join(QStringLiteral(", ")),
             QStringLiteral("%1").arg(analysis.events.size(), 2, 10, QLatin1Char('0')),
             QString::number(analysis.durationSec, 'f', 2),
             VideoStoryTemplate::socialNeedIds().join(QStringLiteral(", ")),
             VideoStoryTemplate::narrativeMechanismIds().join(QStringLiteral(", ")),
             contextBlock);
}

QString VideoStoryExtractor::_buildSubtitleStage2DirectorPrompt(
    const SubtitleTimelineAnalysis &analysis,
    const QJsonObject &stage1Blueprint,
    const QString &replyFileName) const
{
    const QString blueprintJson = QString::fromUtf8(
        QJsonDocument(stage1Blueprint).toJson(QJsonDocument::Indented));

    return QStringLiteral(
        "You are a Film Director converting Stage 1's dramatic blueprint and the exact subtitle timeline into the final reusable Video Story Template JSON.\n\n"
        "ORIGINAL PREPROCESSED TIMELINE:\n%1\n\n"
        "STAGE 1 DRAMATIC BLUEPRINT:\n%2\n\n"
        "STRICT STAGE-2 DIRECTING & PRECISION RULES:\n"
        "1. Preserve Stage 1's cohesive `macroScenes` (including `partNumber`), DNA fields (`socialNeedId`, `narrativeMechanismId`, `suggestedPartCount`, "
        "`hookMechanic`, `escalationPattern`, `cliffhangerPattern`), and consistent `castRoles` speaker names. Do NOT split short silent pauses into empty scenes.\n"
        "2. Inside each Scene, build concrete timed `subscenes` (inferred directorial shots):\n"
        "   - Every SILENT_GAP and SFX_ONLY event MUST be its own subscene with `speechKind`: \"Silent / Music only\" and `transcript`: \"\" "
        "(describe the inferred visual action & sound cue in `actionSummary`).\n"
        "   - Every speaker turn change (especially EXPLICIT_SPEAKER_CHANGE) MUST be its own subscene with intentional shot/reverse-shot coverage "
        "(`Over-the-Shoulder (OTS)`, `Close-Up (CU)`, `Medium Close-Up (MCU)`, `Two-Shot`, `Insert / Detail Shot`). NEVER merge two speakers into one subscene.\n"
        "   - Merge consecutive mid-sentence choppy fragments by the SAME speaker into ONE subscene, unless an emotional turn or punchline warrants a deliberate closer cut.\n"
        "   - Use PURPOSEFUL `cameraMotion` variety across the arc (`Push-in / Zoom in` on realizations/escalations, `Tracking / Follow` on entrances/movement, "
        "`Pan / Tilt` on reveals/crowd reactions, `Handheld` on raw confrontation, `Static` on composed/deadpan holds) — ALWAYS use exact canonical labels.\n"
        "   - Keep every `actionSummary` strictly SIMPLE and 3D-filmable (conversations, standing, turning, handing over an object, entering a room, glancing at a phone — NEVER fighting, brawls, car chases, or stunts).\n"
        "3. 100% VERBATIM TRANSCRIPT FIDELITY:\n"
        "   - Every spoken word from every SPEECH event E01..E%3 MUST appear verbatim and in chronological order across subscene `transcript` fields.\n"
        "   - Never drop words, never invent spoken words, and never put `[SFX]` brackets inside `transcript`.\n"
        "4. CONTIGUOUS TIMESTAMPS:\n"
        "   - Subscenes must form an unbroken chain from 0.00 to %4s (`sub[i].endSec == sub[i+1].startSec`).\n"
        "5. ANTI-COPYING ORIGINALITY:\n"
        "   - Keep `transcript` verbatim for rhythm study, BUT keep `actionSummary`, `subjectsDescription`, `backgroundDescription`, `hookMechanic`, `escalationPattern`, and `cliffhangerPattern` archetypal and reusable "
        "(NO copied proper names, cities, brands, or specific dollar amounts from the transcript).\n\n"
        "CONTROLLED VOCABULARIES (use these exact canonical labels):\n"
        "- emotionalGoal: [%5]\n"
        "- speechKind: [%6]\n"
        "- sceneKind: [%7]\n"
        "- viewKind: [%8]\n"
        "- cameraMotion: [%9]\n\n"
        "Write ONE strict JSON object to '%10' (or output ONLY that JSON object as plain text, no markdown fences):\n"
        "{\n"
        "  \"audioTranscribed\": true,\n"
        "  \"language\": \"English\",\n"
        "  \"socialNeedId\": \"significance\",\n"
        "  \"narrativeMechanismId\": \"status_reversal\",\n"
        "  \"suggestedPartCount\": 1,\n"
        "  \"hookMechanic\": \"Abstract 0-15s hook mechanic\",\n"
        "  \"escalationPattern\": \"Abstract cost/hope escalation cadence\",\n"
        "  \"cliffhangerPattern\": \"Abstract turning-point/part-ending mechanic\",\n"
        "  \"overallSummary\": \"1-2 sentence reusable story pattern summary\",\n"
        "  \"emotionalArcSummary\": \"e.g. Curiosity -> Tension -> Discovery -> Triumph\",\n"
        "  \"scenes\": [\n"
        "    {\n"
        "      \"title\": \"Short dramatic beat title\",\n"
        "      \"partNumber\": 1,\n"
        "      \"phraseTranscript\": \"Combined verbatim spoken text across this scene's subscenes\",\n"
        "      \"emotionalGoal\": \"Curiosity\",\n"
        "      \"emotionalGoalNote\": \"Psychological retention mechanism of why this beat works\",\n"
        "      \"sceneKind\": \"Hook\",\n"
        "      \"subscenes\": [\n"
        "        {\n"
        "          \"startSec\": 0.0,\n"
        "          \"endSec\": 2.4,\n"
        "          \"transcript\": \"Exact verbatim spoken slice (EMPTY string if silent/SFX-only beat)\",\n"
        "          \"emotionalGoal\": \"Curiosity\",\n"
        "          \"emotionalGoalNote\": \"Specific emotional goal of this shot\",\n"
        "          \"speechKind\": \"On-camera dialogue\",\n"
        "          \"speaker\": \"Protagonist / Antagonist / Ally / Narrator / None\",\n"
        "          \"speechTone\": \"measured, candid, urgent, silent, etc.\",\n"
        "          \"sceneKind\": \"Hook\",\n"
        "          \"actionSummary\": \"Simple grounded 3D-filmable visual staging inferred from timing & dialogue (reusable, no copied names/brands)\",\n"
        "          \"viewKind\": \"Medium Close-Up (MCU)\",\n"
        "          \"cameraMotion\": \"Push-in / Zoom in\",\n"
        "          \"subjectsDescription\": \"Archetypal character role, expression & body language\",\n"
        "          \"backgroundDescription\": \"Archetypal setting & lighting mood\"\n"
        "        }\n"
        "      ]\n"
        "    }\n"
        "  ]\n"
        "}\n")
        .arg(analysis.formatForPrompt(),
             blueprintJson,
             QStringLiteral("%1").arg(analysis.events.size(), 2, 10, QLatin1Char('0')),
             QString::number(analysis.durationSec, 'f', 2),
             VideoStoryTemplate::emotionalGoalPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::speechKindPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::sceneKindPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::viewKindPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::cameraMotionPresets().join(QStringLiteral(", ")),
             replyFileName);
}

QString VideoStoryExtractor::_buildSubtitleSingleStagePrompt(
    const SubtitleTimelineAnalysis &analysis,
    const QString &replyFileName,
    const QString &sourceContextHint,
    int suggestedPartCountHint) const
{
    QString contextBlock;
    if (!sourceContextHint.trimmed().isEmpty() || suggestedPartCountHint > 1)
    {
        contextBlock = QStringLiteral("SOURCE SERIES & EPISODE BOUNDARY CONTEXT (structure/partNumber alignment only — NEVER copy proper names):\n")
            + sourceContextHint.trimmed() + QStringLiteral("\n\n");
    }
    return QStringLiteral(
        "You are an expert Story Structure Analyst & Film Director building an ORIGINAL, REUSABLE Video Story Template from SUBTITLES ONLY "
        "(no video file is provided, intentionally so we capture the emotional & dramatic skeleton without copying the original visuals).\n\n"
        "%10%1\n\n"
        "STRICT DEDUCTION & TEMPLATE RULES:\n"
        "1. SCENE BOUNDARIES: Group choppy mid-sentence fragments into cohesive dramatic scenes (~4-7 scenes for a 30-60s piece). "
        "Attach short silent reaction/transition pauses (<= 5s) inside the scene they resolve or bridge (avoid empty standalone scenes).\n"
        "2. SUBSCENES: Every SILENT_GAP and SFX_ONLY event MUST be its own subscene with `speechKind`: \"Silent / Music only\" and `transcript`: \"\". "
        "Every speaker turn change (EXPLICIT_SPEAKER_CHANGE) MUST be its own subscene (never merge two speakers). Vary `cameraMotion` purposefully across turns.\n"
        "3. VERBATIM TRANSCRIPT: Preserve EVERY spoken word from SPEECH events E01..E%2 verbatim and in chronological order. Never include `[SFX]` tags inside `transcript`.\n"
        "4. CONTIGUOUS TIMESTAMPS: Cover 0.00 to %3s continuously with zero gaps and zero overlaps.\n"
        "5. ORIGINALITY: Keep `actionSummary`, `subjectsDescription`, and `backgroundDescription` archetypal and reusable (NO copied proper names, cities, brands, or dollar figures).\n\n"
        "CONTROLLED VOCABULARIES:\n"
        "- emotionalGoal: [%4]\n"
        "- speechKind: [%5]\n"
        "- sceneKind: [%6]\n"
        "- viewKind: [%7]\n"
        "- cameraMotion: [%8]\n\n"
        "Write ONE strict JSON object with a non-empty \"scenes\" array to '%9' (or output ONLY that JSON object, no markdown fences).\n")
        .arg(analysis.formatForPrompt(),
             QStringLiteral("%1").arg(analysis.events.size(), 2, 10, QLatin1Char('0')),
             QString::number(analysis.durationSec, 'f', 2),
             VideoStoryTemplate::emotionalGoalPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::speechKindPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::sceneKindPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::viewKindPresets().join(QStringLiteral(", ")),
             VideoStoryTemplate::cameraMotionPresets().join(QStringLiteral(", ")),
             replyFileName,
             contextBlock);
}

QString VideoStoryExtractor::_buildSubtitleRepairPrompt(
    const SubtitleTimelineAnalysis &analysis,
    const VideoStoryTemplate &draft,
    const QStringList &issues,
    const QString &replyFileName) const
{
    QJsonObject draftSummary{
        {QStringLiteral("language"), draft.language},
        {QStringLiteral("overallSummary"), draft.overallSummary},
        {QStringLiteral("emotionalArcSummary"), draft.emotionalArcSummary},
        {QStringLiteral("scenes"), draft.toJson().value(QStringLiteral("scenes"))},
    };
    const QString draftJson = QString::fromUtf8(QJsonDocument(draftSummary).toJson(QJsonDocument::Indented));

    return QStringLiteral(
        "You are a Story Template Quality Editor. Fix ONLY the specific validation defects listed below while preserving the rest of the template.\n\n"
        "VALIDATION DEFECTS TO FIX:\n- %1\n\n"
        "SOURCE PREPROCESSED TIMELINE:\n%2\n\n"
        "CURRENT DRAFT TEMPLATE:\n%3\n\n"
        "Keep every spoken word verbatim in order, keep every SILENT_GAP/SFX_ONLY as its own `Silent / Music only` subscene with empty `transcript`, "
        "keep speakers separated across turns, keep timestamps contiguous from 0.00 to %4s, and keep visual descriptions archetypal (no copied names/brands).\n"
        "Write the repaired JSON object (same schema with \"scenes\" array) to '%5' (or output ONLY that JSON object).\n")
        .arg(issues.join(QStringLiteral("\n- ")),
             analysis.formatForPrompt(),
             draftJson,
             QString::number(analysis.durationSec, 'f', 2),
             replyFileName);
}

QCoro::Task<QJsonObject> VideoStoryExtractor::_runCliJson(
    AbstractCli *cli,
    const QString &templateDirPath,
    const QString &prompt,
    const QString &replyFileName,
    const QString &requiredArrayKey,
    const QString &alternateArrayKey,
    QString *outError,
    bool *outHardStop)
{
    if (outHardStop) *outHardStop = false;
    if (!cli)
    {
        if (outError) *outError = tr("No AI CLI selected.");
        co_return {};
    }

    auto hasExpectedKey = [&](const QJsonObject &obj) {
        if (obj.isEmpty())
        {
            return false;
        }
        if (!requiredArrayKey.isEmpty() && !obj.value(requiredArrayKey).toArray().isEmpty())
        {
            return true;
        }
        if (!alternateArrayKey.isEmpty() && !obj.value(alternateArrayKey).toArray().isEmpty())
        {
            return true;
        }
        return false;
    };

    QString activePrompt = prompt;
    for (int attempt = 1; attempt <= 2; ++attempt)
    {
        if (m_cancelled)
        {
            co_return {};
        }

        // Remove any stale reply file before invoking.
        QFile::remove(QDir(templateDirPath).absoluteFilePath(replyFileName));

        const CliRunResult res = co_await cli->runPrompt(activePrompt, templateDirPath);
        if (m_cancelled)
        {
            co_return {};
        }

        const QString fileReply = readAndRemoveReplyFile(templateDirPath, cli, replyFileName);
        QJsonObject parsed = extractFirstJsonObject(fileReply);
        if (!hasExpectedKey(parsed))
        {
            parsed = extractFirstJsonObject(res.output);
        }
        if (hasExpectedKey(parsed))
        {
            co_return parsed;
        }

        const CliErrorKind errKind = cli->classifyError(res.errorOutput + QLatin1Char('\n') + res.output);
        if (errKind == CliErrorKind::AuthRequired)
        {
            if (outHardStop) *outHardStop = true;
            if (outError)
            {
                *outError = tr("%1 requires authentication. Please log in and retry.").arg(cli->getName());
            }
            co_return {};
        }
        if (errKind == CliErrorKind::QuotaExceeded)
        {
            if (outHardStop) *outHardStop = true;
            if (outError)
            {
                *outError = tr("%1 hit its quota/rate limit. Select another CLI and retry.").arg(cli->getName());
            }
            co_return {};
        }

        if (attempt == 1)
        {
            emit progressChanged(72, tr("Retrying %1 for strict JSON output...").arg(cli->getName()));
            activePrompt = prompt + QStringLiteral(
                "\n\nPREVIOUS ATTEMPT FAILED VALIDATION: Output ONLY ONE valid JSON object with a non-empty "
                "\"%1\" array (no prose or markdown outside the JSON).").arg(requiredArrayKey);
        }
        else if (outError)
        {
            const QString errTail = res.errorOutput.trimmed().right(300);
            *outError = res.processStarted
                ? tr("%1 returned invalid JSON (exit %2). %3")
                      .arg(cli->getName()).arg(res.exitCode).arg(errTail)
                : tr("Could not launch %1.").arg(cli->getName());
        }
    }

    co_return {};
}

QCoro::Task<QJsonObject> VideoStoryExtractor::_runCliAnalysis(
    AbstractCli *cli,
    const QString &templateDirPath,
    const QString &prompt,
    const QString &replyFileName,
    QString *outError)
{
    co_return co_await _runCliJson(
        cli, templateDirPath, prompt, replyFileName,
        QStringLiteral("scenes"), QString{}, outError, nullptr);
}

QCoro::Task<bool> VideoStoryExtractor::_runSubtitleOnlyAiPipeline(
    VideoStoryTemplate &tpl,
    const SubtitleTimelineAnalysis &analysis,
    const QString &templateDirPath,
    AbstractCli *cli,
    QString *outError,
    const QString &sourceContextHint,
    int suggestedPartCountHint)
{
    if (!cli)
    {
        if (outError) *outError = tr("No AI CLI selected.");
        co_return false;
    }

    // Stage 1: Story & Scene Architect (deduce cast roles, silent visual beats, cohesive macro scenes).
    emit progressChanged(22, tr("Stage 1/2: Deducing story beats, speakers & silent gaps with %1...")
                                  .arg(cli->getName()));
    const QString s1Reply = QStringLiteral("story_template_subtitles_stage1.json");
    const QString s1Prompt = _buildSubtitleStage1ArchitectPrompt(
        analysis, s1Reply, sourceContextHint, suggestedPartCountHint);
    QString s1Error;
    bool hardStop = false;
    const QJsonObject s1Obj = co_await _runCliJson(
        cli, templateDirPath, s1Prompt, s1Reply,
        QStringLiteral("macroScenes"), QStringLiteral("scenes"), &s1Error, &hardStop);
    if (m_cancelled)
    {
        co_return false;
    }
    if (hardStop)
    {
        if (outError) *outError = s1Error;
        co_return false;
    }

    QJsonObject finalAnalysisObj;
    QString s2Error;

    // Fast path: if CLI directly emitted a full "scenes" payload (e.g., single-shot CLI/mock), use it directly.
    if (!s1Obj.value(QStringLiteral("scenes")).toArray().isEmpty()
        && s1Obj.value(QStringLiteral("macroScenes")).toArray().isEmpty())
    {
        finalAnalysisObj = s1Obj;
    }
    else if (!s1Obj.value(QStringLiteral("macroScenes")).toArray().isEmpty())
    {
        // Stage 2: Shot Director & Template Builder (turn blueprint + timeline into timed subscenes).
        emit progressChanged(56, tr("Stage 2/2: Directing shots, pacing & emotional tags with %1...")
                                      .arg(cli->getName()));
        const QString s2Reply = QStringLiteral("story_template_subtitles_stage2.json");
        const QString s2Prompt = _buildSubtitleStage2DirectorPrompt(analysis, s1Obj, s2Reply);
        finalAnalysisObj = co_await _runCliJson(
            cli, templateDirPath, s2Prompt, s2Reply,
            QStringLiteral("scenes"), QString{}, &s2Error, &hardStop);
        if (m_cancelled)
        {
            co_return false;
        }
        if (hardStop)
        {
            if (outError) *outError = s2Error;
            co_return false;
        }
    }

    // Graceful degradation: if 2-stage didn't produce scenes (and not auth/quota), try single-stage preprocessed prompt.
    if (finalAnalysisObj.isEmpty() && !hardStop)
    {
        emit progressChanged(68, tr("Running single-pass subtitle deduction with %1...").arg(cli->getName()));
        const QString singleReply = QStringLiteral("story_template_subtitles_single.json");
        const QString singlePrompt = _buildSubtitleSingleStagePrompt(
            analysis, singleReply, sourceContextHint, suggestedPartCountHint);
        QString singleErr;
        finalAnalysisObj = co_await _runCliJson(
            cli, templateDirPath, singlePrompt, singleReply,
            QStringLiteral("scenes"), QString{}, &singleErr, &hardStop);
        if (m_cancelled)
        {
            co_return false;
        }
        if (finalAnalysisObj.isEmpty())
        {
            if (outError)
            {
                *outError = !singleErr.isEmpty() ? singleErr : (!s2Error.isEmpty() ? s2Error : s1Error);
            }
            co_return false;
        }
    }

    QString parseErr;
    VideoStoryTemplate candidate = tpl;
    // Inherit Stage 1 Story DNA fields in case Stage 2 omitted any top-level DNA key.
    if (!s1Obj.isEmpty())
    {
        const QString s1Need = VideoStoryTemplate::normalizeSocialNeedId(
            s1Obj.value(QStringLiteral("socialNeedId")).toString());
        if (!s1Need.isEmpty()) candidate.socialNeedId = s1Need;
        const QString s1Mech = VideoStoryTemplate::normalizeNarrativeMechanismId(
            s1Obj.value(QStringLiteral("narrativeMechanismId")).toString());
        if (!s1Mech.isEmpty()) candidate.narrativeMechanismId = s1Mech;
        if (!s1Obj.value(QStringLiteral("hookMechanic")).toString().trimmed().isEmpty())
            candidate.hookMechanic = s1Obj.value(QStringLiteral("hookMechanic")).toString().trimmed();
        if (!s1Obj.value(QStringLiteral("escalationPattern")).toString().trimmed().isEmpty())
            candidate.escalationPattern = s1Obj.value(QStringLiteral("escalationPattern")).toString().trimmed();
        if (!s1Obj.value(QStringLiteral("cliffhangerPattern")).toString().trimmed().isEmpty())
            candidate.cliffhangerPattern = s1Obj.value(QStringLiteral("cliffhangerPattern")).toString().trimmed();
        const int s1Parts = s1Obj.value(QStringLiteral("suggestedPartCount")).toInt(0);
        if (s1Parts >= 1) candidate.suggestedPartCount = qBound(1, s1Parts, 60);
        if (s1Obj.value(QStringLiteral("hasColdOpenPreview")).toBool(false))
            candidate.hasColdOpenPreview = true;
        const QString s1ColdPat = s1Obj.value(QStringLiteral("coldOpenPreviewPattern")).toString().trimmed();
        if (!s1ColdPat.isEmpty()) candidate.coldOpenPreviewPattern = s1ColdPat;
        const QJsonArray s1Cands = s1Obj.value(QStringLiteral("intensePreviewCandidates")).toArray();
        if (!s1Cands.isEmpty())
        {
            candidate.intensePreviewCandidates.clear();
            for (const QJsonValue &cv : s1Cands)
            {
                const QString s = cv.toString().trimmed();
                if (!s.isEmpty()) candidate.intensePreviewCandidates.append(s);
            }
        }
    }
    if (!applyCliAnalysisJson(finalAnalysisObj, candidate, nullptr, &parseErr))
    {
        if (outError) *outError = parseErr;
        co_return false;
    }
    if (candidate.socialNeedId.isEmpty()) candidate.socialNeedId = QStringLiteral("significance");
    if (candidate.narrativeMechanismId.isEmpty()) candidate.narrativeMechanismId = QStringLiteral("status_reversal");
    if (candidate.suggestedPartCount < 1) candidate.suggestedPartCount = candidate.effectiveSuggestedPartCount();

    // Deterministic post-validation & auto-repair (0ms).
    emit progressChanged(84, tr("Validating transcript fidelity, silent beats & timeline contiguity..."));
    QStringList issues = validateAndRepairSubtitleTemplate(candidate, analysis);

    // Conditional surgical repair pass ONLY when validation detects a real defect.
    if (!issues.isEmpty() && !m_cancelled)
    {
        emit progressChanged(88, tr("Refining %1 detected subtitle alignment issue(s) with %2...")
                                      .arg(issues.size()).arg(cli->getName()));
        const QString repairReply = QStringLiteral("story_template_subtitles_repair.json");
        const QString repairPrompt = _buildSubtitleRepairPrompt(analysis, candidate, issues, repairReply);
        QString repairErr;
        bool repairHardStop = false;
        const QJsonObject repairedObj = co_await _runCliJson(
            cli, templateDirPath, repairPrompt, repairReply,
            QStringLiteral("scenes"), QString{}, &repairErr, &repairHardStop);
        if (!m_cancelled && !repairedObj.isEmpty())
        {
            VideoStoryTemplate repaired = candidate;
            if (applyCliAnalysisJson(repairedObj, repaired, nullptr, nullptr))
            {
                const QStringList repairedIssues = validateAndRepairSubtitleTemplate(repaired, analysis);
                if (repairedIssues.size() <= issues.size())
                {
                    candidate = repaired;
                    issues = repairedIssues;
                }
            }
        }
    }

    tpl = candidate;
    tpl.inputMode = QStringLiteral("subtitles_only");
    tpl.extractorCli = cli->getName();
    co_return true;
}

QCoro::Task<ExtractionResult> VideoStoryExtractor::_extractFromSubtitlesOnly(
    ExtractionOptions options, AbstractCli *cli)
{
    ExtractionResult result;

    QString parseErr;
    QList<SrtCue> cues;
    QString baseName = options.customTemplateName.trimmed();
    QString rawText = options.rawSubtitleContent;

    if (!options.importedSrtPath.trimmed().isEmpty() && QFileInfo::exists(options.importedSrtPath))
    {
        emit progressChanged(5, tr("Parsing subtitle file..."));
        cues = SrtParser::parseFile(options.importedSrtPath, &parseErr);
        if (baseName.isEmpty())
        {
            baseName = QFileInfo(options.importedSrtPath).completeBaseName();
        }
    }
    else if (!rawText.trimmed().isEmpty())
    {
        emit progressChanged(5, tr("Parsing pasted subtitles..."));
        cues = SrtParser::parse(rawText, &parseErr);
        if (baseName.isEmpty())
        {
            baseName = QStringLiteral("Subtitles Story");
        }
    }
    else
    {
        result.errorMessage = tr("Import a subtitle file (.srt / .vtt) or paste subtitles before extracting.");
        co_return result;
    }

    if (cues.isEmpty())
    {
        result.errorMessage = parseErr.isEmpty()
            ? tr("No valid timed cues were found in the subtitle file.")
            : parseErr;
        co_return result;
    }

    emit progressChanged(12, tr("Analyzing subtitle pacing, speaker turns & silent beats (%1 cues)...")
                                  .arg(cues.size()));
    const SubtitleTimelineAnalysis analysis = SrtParser::analyzeTimeline(cues);

    VideoStoryTemplate tpl;
    tpl.id = options.existingTemplateId.trimmed().isEmpty()
        ? m_store->createTemplateId(baseName.isEmpty() ? QStringLiteral("subtitles") : baseName)
        : options.existingTemplateId.trimmed();
    tpl.name = baseName.isEmpty() ? tpl.id : baseName;
    tpl.sourceVideoPath.clear();
    tpl.sourceUrl = options.sourceUrl.trimmed();
    tpl.inputMode = QStringLiteral("subtitles_only");
    tpl.durationSec = analysis.durationSec;
    if (analysis.coldOpen.detected)
    {
        tpl.hasColdOpenPreview = true;
        tpl.trueBeginSec = analysis.coldOpen.trueBeginSec;
        tpl.coldOpenReplayStartSec = analysis.coldOpen.replayStartSec;
        tpl.coldOpenReplayEndSec = analysis.coldOpen.replayEndSec;
    }
    if (options.suggestedPartCountHint >= 1)
    {
        tpl.suggestedPartCount = qBound(1, options.suggestedPartCountHint, 60);
    }
    tpl.width = 0;
    tpl.height = 0;
    tpl.fps = 0.0;
    tpl.hasAudio = false;
    tpl.extractorCli = cli ? cli->getName() : QString{};
    tpl.transcriptCues = cues;
    tpl.transcriptSource = QStringLiteral("srt");

    const QDir tplDir = m_store->templateDir(tpl.id);
    QDir().mkpath(tplDir.absolutePath());

    if (!options.importedSrtPath.trimmed().isEmpty() && QFileInfo::exists(options.importedSrtPath))
    {
        QString copyErr;
        const QString relSrt = m_store->importSrtFile(tpl.id, options.importedSrtPath, &copyErr);
        if (!relSrt.isEmpty())
        {
            tpl.srtRelPath = relSrt;
        }
    }
    else
    {
        QString writeErr;
        const QString relSrt = m_store->saveSrtContent(tpl.id, SrtParser::toSrt(cues), &writeErr);
        if (!relSrt.isEmpty())
        {
            tpl.srtRelPath = relSrt;
        }
    }

    bool cliSuccess = false;
    QString cliError;
    if (cli)
    {
        cliSuccess = co_await _runSubtitleOnlyAiPipeline(
            tpl, analysis, tplDir.absolutePath(), cli, &cliError,
            options.sourceContextHint, options.suggestedPartCountHint);
        if (m_cancelled)
        {
            result.cancelled = true;
            co_return result;
        }
    }

    if (!cliSuccess)
    {
        result.usedFallbackWithoutCli = true;
        buildSubtitleFallbackScenes(tpl, analysis);
        const QString msg = cli
            ? tr("AI CLI subtitle deduction failed (%1). Built deterministic scenes from subtitle gaps & turns — you can edit or click Re-analyze.")
                  .arg(cliError.isEmpty() ? tr("unknown error") : cliError)
            : tr("No AI CLI selected. Built deterministic scenes from subtitle gaps & turns.");
        result.warningMessage = msg;
        emit warningRaised(msg);
    }

    emit progressChanged(94, tr("Saving subtitle-only story template..."));
    QString saveErr;
    if (!m_store->saveTemplate(tpl, &saveErr))
    {
        result.errorMessage = saveErr;
        co_return result;
    }

    emit progressChanged(100, tr("Deduced %1 scenes (%2 beats) from subtitles.")
                                   .arg(tpl.scenes.size()).arg(tpl.totalSubsceneCount()));
    result.ok = true;
    result.storyTemplate = tpl;
    co_return result;
}

QCoro::Task<ExtractionResult> VideoStoryExtractor::extract(ExtractionOptions options, AbstractCli *cli)
{
    ExtractionResult result;
    m_cancelled = false;

    if (!m_store)
    {
        result.errorMessage = tr("Template store is not initialized.");
        co_return result;
    }

    const bool hasVideo = !options.subtitleOnlyMode
        && !options.sourceVideoPath.trimmed().isEmpty()
        && QFileInfo::exists(options.sourceVideoPath);
    const bool hasSubtitles = (!options.importedSrtPath.trimmed().isEmpty()
                               && QFileInfo::exists(options.importedSrtPath))
        || !options.rawSubtitleContent.trimmed().isEmpty();

    if (options.subtitleOnlyMode || (!hasVideo && hasSubtitles))
    {
        co_return co_await _extractFromSubtitlesOnly(std::move(options), cli);
    }

    if (!hasVideo)
    {
        result.errorMessage = tr("Provide a video file (with optional subtitles) or a subtitle file (.srt / .vtt).");
        co_return result;
    }

    emit progressChanged(4, tr("Probing video & detecting camera cuts with FFmpeg..."));
    const auto cuts = co_await VideoClipProcessing::detectCameraCuts(
        options.sourceVideoPath, options.sceneThreshold, options.minShotSec);
    if (m_cancelled)
    {
        result.cancelled = true;
        co_return result;
    }
    if (!cuts.error.isEmpty() || cuts.shots.isEmpty())
    {
        result.errorMessage = cuts.error.isEmpty()
            ? tr("Failed to detect shots in video.")
            : cuts.error;
        co_return result;
    }

    VideoStoryTemplate tpl;
    const QFileInfo videoFi(options.sourceVideoPath);
    tpl.id = options.existingTemplateId.trimmed().isEmpty()
        ? m_store->createTemplateId(videoFi.completeBaseName())
        : options.existingTemplateId.trimmed();
    tpl.name = options.customTemplateName.trimmed().isEmpty()
        ? videoFi.completeBaseName()
        : options.customTemplateName.trimmed();
    tpl.sourceVideoPath = videoFi.absoluteFilePath();
    tpl.inputMode = QStringLiteral("video");
    tpl.durationSec = cuts.metadata.durationSec;
    tpl.width = cuts.metadata.width;
    tpl.height = cuts.metadata.height;
    tpl.fps = cuts.metadata.fps;
    tpl.hasAudio = cuts.metadata.hasAudio;
    tpl.extractorCli = cli ? cli->getName() : QString{};

    const QDir tplDir = m_store->templateDir(tpl.id);
    QDir().mkpath(tplDir.absoluteFilePath(QStringLiteral("frames")));
    QDir().mkpath(tplDir.absoluteFilePath(QStringLiteral("clips")));
    const QString workDirPath = tplDir.absoluteFilePath(QStringLiteral("work"));
    QDir().mkpath(workDirPath);

    // Stage 2: Extract lightweight keyframes for each candidate camera shot.
    QList<QPair<double, double>> candidateShots;
    QList<QStringList> shotFrameRels;
    candidateShots.reserve(cuts.shots.size());
    shotFrameRels.reserve(cuts.shots.size());

    const bool extractAllThree = cuts.shots.size() <= 30;
    for (int i = 0; i < cuts.shots.size(); ++i)
    {
        if (m_cancelled)
        {
            result.cancelled = true;
            co_return result;
        }
        const auto &shot = cuts.shots[i];
        candidateShots.append({shot.startSec, shot.endSec});

        const int pct = 15 + int((20.0 * (i + 1)) / qMax(1, cuts.shots.size()));
        emit progressChanged(pct, tr("Extracting keyframes for shot %1 / %2...")
                                      .arg(i + 1).arg(cuts.shots.size()));

        const double dur = qMax(0.05, shot.endSec - shot.startSec);
        const double startTs = qMin(shot.endSec - 0.02, shot.startSec + qMin(0.12, dur * 0.15));
        const double midTs = shot.startSec + dur * 0.5;
        const double endTs = qMax(shot.startSec + 0.02, shot.endSec - qMin(0.12, dur * 0.15));

        const QString prefix = QStringLiteral("frames/shot_%1").arg(i + 1, 3, 10, QLatin1Char('0'));
        QStringList rels;

        const QString startRel = prefix + QStringLiteral("_start.jpg");
        const auto rStart = co_await VideoClipProcessing::extractFrame(
            tpl.sourceVideoPath, startTs, tplDir.absoluteFilePath(startRel), 360);
        rels << (rStart.error.isEmpty() ? startRel : QString{});

        const QString midRel = prefix + QStringLiteral("_mid.jpg");
        const auto rMid = co_await VideoClipProcessing::extractFrame(
            tpl.sourceVideoPath, midTs, tplDir.absoluteFilePath(midRel), 360);
        rels << (rMid.error.isEmpty() ? midRel : QString{});

        if (extractAllThree)
        {
            const QString endRel = prefix + QStringLiteral("_end.jpg");
            const auto rEnd = co_await VideoClipProcessing::extractFrame(
                tpl.sourceVideoPath, endTs, tplDir.absoluteFilePath(endRel), 360);
            rels << (rEnd.error.isEmpty() ? endRel : QString{});
        }
        else
        {
            rels << QString{};
        }

        shotFrameRels.append(rels);
    }

    // Stage 3: Transcript acquisition (.srt -> local Whisper -> AI CLI audio).
    QString audioRelPath;
    if (!options.importedSrtPath.trimmed().isEmpty() && QFileInfo::exists(options.importedSrtPath))
    {
        emit progressChanged(36, tr("Importing .srt subtitles..."));
        QString srtErr;
        const QString relSrt = m_store->importSrtFile(tpl.id, options.importedSrtPath, &srtErr);
        if (!relSrt.isEmpty())
        {
            tpl.srtRelPath = relSrt;
            const auto cues = SrtParser::parseFile(tplDir.absoluteFilePath(relSrt), &srtErr);
            if (!cues.isEmpty())
            {
                tpl.transcriptCues = cues;
                tpl.transcriptSource = QStringLiteral("srt");
            }
            else if (!srtErr.isEmpty())
            {
                result.warningMessage = srtErr;
                emit warningRaised(srtErr);
            }
        }
    }
    else if (tpl.hasAudio)
    {
        emit progressChanged(36, tr("Extracting audio track for transcription..."));
        audioRelPath = QStringLiteral("work/audio.mp3");
        const auto audioRes = co_await VideoClipProcessing::extractAudio(
            tpl.sourceVideoPath, tplDir.absoluteFilePath(audioRelPath));
        if (audioRes.error.isEmpty())
        {
            const auto whisperCues = co_await _tryLocalWhisperTranscribe(
                tplDir.absoluteFilePath(audioRelPath), workDirPath);
            if (m_cancelled)
            {
                result.cancelled = true;
                co_return result;
            }
            if (!whisperCues.isEmpty())
            {
                tpl.transcriptCues = whisperCues;
                tpl.transcriptSource = QStringLiteral("whisper");
                saveSrtToTemplate(tplDir.absolutePath(), whisperCues);
                tpl.srtRelPath = QStringLiteral("transcript.srt");
            }
        }
        else
        {
            audioRelPath.clear();
        }
    }

    // Stage 4: AI CLI analysis (grouping camera cuts into scenes/subscenes + tags + transcript).
    bool cliSuccess = false;
    bool audioTranscribed = !tpl.transcriptCues.isEmpty() || !tpl.hasAudio;
    QString cliError;

    if (cli)
    {
        emit progressChanged(52, tr("Analyzing scenes, emotions & shot grammar with %1 (%2 cuts)...")
                                      .arg(cli->getName()).arg(candidateShots.size()));
        const QString replyFile = QStringLiteral("story_template_analysis.json");
        const QString prompt = _buildAnalysisPrompt(tpl, candidateShots, shotFrameRels, audioRelPath, replyFile);
        const QJsonObject analysisObj = co_await _runCliAnalysis(
            cli, tplDir.absolutePath(), prompt, replyFile, &cliError);
        if (m_cancelled)
        {
            result.cancelled = true;
            co_return result;
        }
        if (!analysisObj.isEmpty())
        {
            QString parseErr;
            if (applyCliAnalysisJson(analysisObj, tpl, &audioTranscribed, &parseErr))
            {
                cliSuccess = true;
                attachClosestFrames(tpl, candidateShots, shotFrameRels);
                if (!tpl.transcriptCues.isEmpty() && tpl.srtRelPath.isEmpty())
                {
                    saveSrtToTemplate(tplDir.absolutePath(), tpl.transcriptCues);
                    tpl.srtRelPath = QStringLiteral("transcript.srt");
                }
            }
            else if (!parseErr.isEmpty())
            {
                cliError = parseErr;
            }
        }
    }

    // Clean up transient work folder (extracted audio, etc.).
    QDir(workDirPath).removeRecursively();

    if (!cliSuccess)
    {
        result.usedFallbackWithoutCli = true;
        buildFallbackScenes(tpl, candidateShots, shotFrameRels);
        const QString msg = cli
            ? tr("AI CLI analysis failed (%1). Loaded FFmpeg camera cuts as a fallback — you can edit or click Re-analyze.")
                  .arg(cliError.isEmpty() ? tr("unknown error") : cliError)
            : tr("No AI CLI selected. Loaded FFmpeg camera cuts directly.");
        result.warningMessage = msg;
        emit warningRaised(msg);
    }
    else if (tpl.hasAudio && tpl.transcriptCues.isEmpty() && !audioTranscribed)
    {
        const QString msg = tr(
            "No speech transcript could be extracted (selected CLI '%1' may not support audio and local Whisper is not installed). "
            "Import an .srt file or switch to a multimodal CLI (e.g. Antigravity / Gemini) and click Re-analyze.")
            .arg(cli ? cli->getName() : QString{});
        result.warningMessage = msg;
        emit warningRaised(msg);
    }

    emit progressChanged(92, tr("Saving template..."));
    QString saveErr;
    if (!m_store->saveTemplate(tpl, &saveErr))
    {
        result.errorMessage = saveErr;
        co_return result;
    }

    emit progressChanged(100, tr("Extracted %1 scenes (%2 subscenes). Slicing small clips in background...")
                                   .arg(tpl.scenes.size()).arg(tpl.totalSubsceneCount()));
    result.ok = true;
    result.storyTemplate = tpl;
    co_return result;
}

QCoro::Task<ExtractionResult> VideoStoryExtractor::reanalyzeAnnotations(
    VideoStoryTemplate currentTemplate, AbstractCli *cli)
{
    ExtractionResult result;
    m_cancelled = false;

    if (!m_store || !cli)
    {
        result.errorMessage = tr("Select an AI CLI before re-analyzing.");
        co_return result;
    }

    // Subtitle-only templates run the dedicated 2-stage Architect -> Director subtitle workflow.
    if (currentTemplate.isSubtitleOnly())
    {
        QList<SrtCue> cues = currentTemplate.transcriptCues;
        if (cues.isEmpty())
        {
            // Synthesize timed cues from existing subscene transcripts if user edited them manually.
            for (const auto &sc : currentTemplate.scenes)
            {
                for (const auto &sub : sc.subscenes)
                {
                    if (!sub.transcript.trimmed().isEmpty())
                    {
                        SrtCue c;
                        c.index = cues.size() + 1;
                        c.startSec = sub.startSec;
                        c.endSec = sub.endSec;
                        c.text = sub.transcript.trimmed();
                        cues.append(c);
                    }
                }
            }
        }
        if (cues.isEmpty())
        {
            result.errorMessage = tr("Template has no subtitles to re-analyze. Import an .srt / .vtt file first.");
            co_return result;
        }
        currentTemplate.transcriptCues = cues;
        const SubtitleTimelineAnalysis analysis = SrtParser::analyzeTimeline(cues);
        const QDir tplDir = m_store->templateDir(currentTemplate.id);
        QDir().mkpath(tplDir.absolutePath());

        QString cliError;
        const bool ok = co_await _runSubtitleOnlyAiPipeline(
            currentTemplate, analysis, tplDir.absolutePath(), cli, &cliError);
        if (m_cancelled)
        {
            result.cancelled = true;
            co_return result;
        }
        if (!ok)
        {
            result.errorMessage = cliError.isEmpty() ? tr("Subtitle re-analysis failed.") : cliError;
            co_return result;
        }

        QString saveErr;
        if (!m_store->saveTemplate(currentTemplate, &saveErr))
        {
            result.errorMessage = saveErr;
            co_return result;
        }

        emit progressChanged(100, tr("Re-analysis complete (%1 scenes, %2 beats).")
                                       .arg(currentTemplate.scenes.size())
                                       .arg(currentTemplate.totalSubsceneCount()));
        result.ok = true;
        result.storyTemplate = currentTemplate;
        co_return result;
    }

    const QDir tplDir = m_store->templateDir(currentTemplate.id);
    QDir().mkpath(tplDir.absoluteFilePath(QStringLiteral("frames")));
    const QString workDirPath = tplDir.absoluteFilePath(QStringLiteral("work"));
    QDir().mkpath(workDirPath);

    QList<QPair<double, double>> shots;
    QList<QStringList> frameRels;
    for (const auto &sc : currentTemplate.scenes)
    {
        for (const auto &sub : sc.subscenes)
        {
            shots.append({sub.startSec, sub.endSec});
            frameRels.append({sub.startFrameRelPath, sub.midFrameRelPath, sub.endFrameRelPath});
        }
    }
    if (shots.isEmpty())
    {
        result.errorMessage = tr("Template has no shots to analyze. Open a video and run Extract first.");
        co_return result;
    }

    QString audioRelPath;
    if (currentTemplate.transcriptCues.isEmpty() && currentTemplate.hasAudio
        && QFileInfo::exists(currentTemplate.sourceVideoPath))
    {
        emit progressChanged(25, tr("Extracting audio track for transcription..."));
        audioRelPath = QStringLiteral("work/audio.mp3");
        const auto audioRes = co_await VideoClipProcessing::extractAudio(
            currentTemplate.sourceVideoPath, tplDir.absoluteFilePath(audioRelPath));
        if (!audioRes.error.isEmpty())
        {
            audioRelPath.clear();
        }
    }

    emit progressChanged(45, tr("Re-analyzing %1 shots with %2...").arg(shots.size()).arg(cli->getName()));
    const QString replyFile = QStringLiteral("story_template_reanalysis.json");
    const QString prompt = _buildAnalysisPrompt(currentTemplate, shots, frameRels, audioRelPath, replyFile);

    QString cliError;
    const QJsonObject analysisObj = co_await _runCliAnalysis(
        cli, tplDir.absolutePath(), prompt, replyFile, &cliError);
    QDir(workDirPath).removeRecursively();

    if (m_cancelled)
    {
        result.cancelled = true;
        co_return result;
    }
    if (analysisObj.isEmpty())
    {
        result.errorMessage = cliError.isEmpty() ? tr("Re-analysis failed.") : cliError;
        co_return result;
    }

    // Preserve existing clip files keyed by approximate timestamp range when cuts did not move.
    QHash<QString, QString> existingClipsBySpan;
    for (const auto &sc : currentTemplate.scenes)
    {
        for (const auto &sub : sc.subscenes)
        {
            if (!sub.clipRelPath.isEmpty())
            {
                const QString key = QStringLiteral("%1_%2")
                    .arg(qRound(sub.startSec * 10)).arg(qRound(sub.endSec * 10));
                existingClipsBySpan.insert(key, sub.clipRelPath);
            }
        }
    }

    bool audioTranscribed = true;
    QString parseErr;
    if (!applyCliAnalysisJson(analysisObj, currentTemplate, &audioTranscribed, &parseErr))
    {
        result.errorMessage = parseErr;
        co_return result;
    }
    currentTemplate.extractorCli = cli->getName();
    attachClosestFrames(currentTemplate, shots, frameRels);
    for (auto &sc : currentTemplate.scenes)
    {
        for (auto &sub : sc.subscenes)
        {
            const QString key = QStringLiteral("%1_%2")
                .arg(qRound(sub.startSec * 10)).arg(qRound(sub.endSec * 10));
            if (existingClipsBySpan.contains(key))
            {
                sub.clipRelPath = existingClipsBySpan.value(key);
            }
        }
    }

    if (currentTemplate.hasAudio && currentTemplate.transcriptCues.isEmpty() && !audioTranscribed)
    {
        result.warningMessage = tr(
            "No speech transcript could be extracted with '%1'. Import an .srt file or try a multimodal CLI.")
            .arg(cli->getName());
        emit warningRaised(result.warningMessage);
    }

    QString saveErr;
    if (!m_store->saveTemplate(currentTemplate, &saveErr))
    {
        result.errorMessage = saveErr;
        co_return result;
    }

    emit progressChanged(100, tr("Re-analysis complete (%1 scenes, %2 subscenes).")
                                   .arg(currentTemplate.scenes.size())
                                   .arg(currentTemplate.totalSubsceneCount()));
    result.ok = true;
    result.storyTemplate = currentTemplate;
    co_return result;
}

QCoro::Task<bool> VideoStoryExtractor::ensureClipsAndKeyframes(VideoStoryTemplate tpl)
{
    if (!m_store || tpl.id.isEmpty() || tpl.isSubtitleOnly() || !QFileInfo::exists(tpl.sourceVideoPath))
    {
        co_return false;
    }
    // A pending FFmpeg job can outlive the pane that owns this extractor.
    const QPointer<VideoStoryExtractor> self(this);
    const QDir tplDir = m_store->templateDir(tpl.id);
    QDir().mkpath(tplDir.absoluteFilePath(QStringLiteral("clips")));
    QDir().mkpath(tplDir.absoluteFilePath(QStringLiteral("frames")));

    bool anyUpdated = false;
    for (int sIdx = 0; sIdx < tpl.scenes.size(); ++sIdx)
    {
        auto &sc = tpl.scenes[sIdx];
        for (int subIdx = 0; subIdx < sc.subscenes.size(); ++subIdx)
        {
            if (!self || self->m_cancelled)
            {
                co_return false;
            }
            auto &sub = sc.subscenes[subIdx];
            const QString safeTag = QStringLiteral("S%1_%2")
                .arg(sIdx + 1, 2, 10, QLatin1Char('0'))
                .arg(subIdx + 1, 2, 10, QLatin1Char('0'));

            bool subChanged = false;
            const double dur = qMax(0.05, sub.endSec - sub.startSec);

            // Ensure missing keyframes first (very fast: ~40ms each).
            if (sub.startFrameRelPath.isEmpty() || !QFileInfo::exists(tplDir.absoluteFilePath(sub.startFrameRelPath)))
            {
                const QString rel = QStringLiteral("frames/%1_start.jpg").arg(safeTag);
                const double ts = qMin(sub.endSec - 0.02, sub.startSec + qMin(0.12, dur * 0.15));
                const auto r = co_await VideoClipProcessing::extractFrame(
                    tpl.sourceVideoPath, ts, tplDir.absoluteFilePath(rel), 360);
                if (!self || self->m_cancelled)
                {
                    co_return false;
                }
                if (r.error.isEmpty())
                {
                    sub.startFrameRelPath = rel;
                    subChanged = true;
                }
            }
            if (sub.midFrameRelPath.isEmpty() || !QFileInfo::exists(tplDir.absoluteFilePath(sub.midFrameRelPath)))
            {
                const QString rel = QStringLiteral("frames/%1_mid.jpg").arg(safeTag);
                const auto r = co_await VideoClipProcessing::extractFrame(
                    tpl.sourceVideoPath, sub.startSec + dur * 0.5, tplDir.absoluteFilePath(rel), 360);
                if (!self || self->m_cancelled)
                {
                    co_return false;
                }
                if (r.error.isEmpty())
                {
                    sub.midFrameRelPath = rel;
                    subChanged = true;
                }
            }
            if (sub.endFrameRelPath.isEmpty() || !QFileInfo::exists(tplDir.absoluteFilePath(sub.endFrameRelPath)))
            {
                const QString rel = QStringLiteral("frames/%1_end.jpg").arg(safeTag);
                const double ts = qMax(sub.startSec + 0.02, sub.endSec - qMin(0.12, dur * 0.15));
                const auto r = co_await VideoClipProcessing::extractFrame(
                    tpl.sourceVideoPath, ts, tplDir.absoluteFilePath(rel), 360);
                if (!self || self->m_cancelled)
                {
                    co_return false;
                }
                if (r.error.isEmpty())
                {
                    sub.endFrameRelPath = rel;
                    subChanged = true;
                }
            }

            // Slice small clip if missing.
            if (sub.clipRelPath.isEmpty() || !QFileInfo::exists(tplDir.absoluteFilePath(sub.clipRelPath)))
            {
                const QString clipRel = QStringLiteral("clips/%1.mp4").arg(safeTag);
                const auto r = co_await VideoClipProcessing::sliceClip(
                    tpl.sourceVideoPath, sub.startSec, sub.endSec, tplDir.absoluteFilePath(clipRel));
                if (!self || self->m_cancelled)
                {
                    co_return false;
                }
                if (r.error.isEmpty())
                {
                    sub.clipRelPath = clipRel;
                    subChanged = true;
                }
            }

            if (subChanged)
            {
                anyUpdated = true;
                emit subsceneClipReady(tpl.id, sIdx, subIdx,
                                       sub.clipRelPath,
                                       sub.startFrameRelPath,
                                       sub.midFrameRelPath,
                                       sub.endFrameRelPath);
            }
        }
    }

    co_return anyUpdated;
}

} // namespace StoryTemplates
