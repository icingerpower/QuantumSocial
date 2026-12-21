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
            sub.transcript = subObj.value(QStringLiteral("transcript")).toString().trimmed();
            if (sub.transcript.isEmpty() && !inOutTemplate.transcriptCues.isEmpty())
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
            sub.speechKind = VideoStoryTemplate::normalizePreset(
                subObj.value(QStringLiteral("speechKind")).toString(), speechPresets);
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

QCoro::Task<QJsonObject> VideoStoryExtractor::_runCliAnalysis(
    AbstractCli *cli,
    const QString &templateDirPath,
    const QString &prompt,
    const QString &replyFileName,
    QString *outError)
{
    if (!cli)
    {
        if (outError) *outError = tr("No AI CLI selected.");
        co_return {};
    }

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
        if (parsed.isEmpty())
        {
            parsed = extractFirstJsonObject(res.output);
        }
        if (!parsed.isEmpty() && !parsed.value(QStringLiteral("scenes")).toArray().isEmpty())
        {
            co_return parsed;
        }

        const CliErrorKind errKind = cli->classifyError(res.errorOutput + QLatin1Char('\n') + res.output);
        if (errKind == CliErrorKind::AuthRequired)
        {
            if (outError)
            {
                *outError = tr("%1 requires authentication. Please log in and retry.").arg(cli->getName());
            }
            co_return {};
        }
        if (errKind == CliErrorKind::QuotaExceeded)
        {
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
                "\"scenes\" array (no prose or markdown outside the JSON).");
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

QCoro::Task<ExtractionResult> VideoStoryExtractor::extract(ExtractionOptions options, AbstractCli *cli)
{
    ExtractionResult result;
    m_cancelled = false;

    if (!m_store)
    {
        result.errorMessage = tr("Template store is not initialized.");
        co_return result;
    }
    if (options.sourceVideoPath.trimmed().isEmpty() || !QFileInfo::exists(options.sourceVideoPath))
    {
        result.errorMessage = tr("Video file does not exist.");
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
    if (!m_store || tpl.id.isEmpty() || !QFileInfo::exists(tpl.sourceVideoPath))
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
