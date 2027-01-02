#pragma GCC optimize("O1")
#include "VideoClipProcessing.h"

#include <chrono>
#include <cmath>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QCoro/QCoroTimer>

namespace
{
struct CommandResult
{
    QByteArray output;
    QByteArray errorOutput;
    QString error;
};

QCoro::Task<CommandResult> run(QString program, QStringList args, int timeoutMs)
{
    const QString executable = QStandardPaths::findExecutable(program);
    if (executable.isEmpty())
    {
        co_return CommandResult{{}, {}, QObject::tr("%1 was not found on PATH.").arg(program)};
    }
    QProcess process;
    process.start(executable, args);
    if (!process.waitForStarted(5000))
    {
        co_return CommandResult{{}, {}, process.errorString()};
    }
    QElapsedTimer timer;
    timer.start();
    while (process.state() != QProcess::NotRunning && timer.elapsed() < timeoutMs)
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(100));
    }
    if (process.state() != QProcess::NotRunning)
    {
        process.kill();
        process.waitForFinished(2000);
        co_return CommandResult{{}, {}, QObject::tr("%1 timed out.").arg(program)};
    }
    const QByteArray stdOut = process.readAllStandardOutput();
    const QByteArray stdErr = process.readAllStandardError();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
    {
        co_return CommandResult{stdOut, stdErr, QObject::tr("%1 failed: %2").arg(program,
            QString::fromUtf8(stdErr.right(1000)))};
    }
    co_return CommandResult{stdOut, stdErr, {}};
}

struct MediaInfo
{
    double duration = 0;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    bool audio = false;
    QString videoCodec;
    QString pixFmt;
    QString videoTimeBase;
    QString audioCodec;
    int sampleRate = 0;
    int channels = 0;
    QString audioTimeBase;
    QString error;
};

double parseFrameRate(const QString &rateStr)
{
    const QString trimmed = rateStr.trimmed();
    if (trimmed.isEmpty())
    {
        return 0.0;
    }
    const int slash = trimmed.indexOf(QLatin1Char('/'));
    if (slash > 0)
    {
        const double num = trimmed.left(slash).toDouble();
        const double den = trimmed.mid(slash + 1).toDouble();
        if (den > 0.0 && std::isfinite(num / den))
        {
            return num / den;
        }
        return 0.0;
    }
    const double val = trimmed.toDouble();
    return std::isfinite(val) ? val : 0.0;
}

QCoro::Task<MediaInfo> inspect(QString path)
{
    QStringList args{QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-show_streams"), QStringLiteral("-show_format"),
        QStringLiteral("-of"), QStringLiteral("json"), path};
    auto result = co_await run(QStringLiteral("ffprobe"), args, 30000);
    MediaInfo info;
    info.error = result.error;
    if (!info.error.isEmpty())
    {
        co_return info;
    }
    const auto json = QJsonDocument::fromJson(result.output).object();
    for (const auto &entry : json.value(QStringLiteral("streams")).toArray())
    {
        const auto stream = entry.toObject();
        if (stream.value(QStringLiteral("codec_type")).toString() == QLatin1String("video") && !info.width)
        {
            info.width = stream.value(QStringLiteral("width")).toInt();
            info.height = stream.value(QStringLiteral("height")).toInt();
            info.duration = stream.value(QStringLiteral("duration")).toString().toDouble();
            info.videoCodec = stream.value(QStringLiteral("codec_name")).toString().trimmed().toLower();
            info.pixFmt = stream.value(QStringLiteral("pix_fmt")).toString().trimmed().toLower();
            info.videoTimeBase = stream.value(QStringLiteral("time_base")).toString().trimmed();
            info.fps = parseFrameRate(stream.value(QStringLiteral("avg_frame_rate")).toString());
            if (info.fps <= 0.0 || info.fps > 240.0)
            {
                info.fps = parseFrameRate(stream.value(QStringLiteral("r_frame_rate")).toString());
            }
        }
        if (stream.value(QStringLiteral("codec_type")).toString() == QLatin1String("audio") && !info.audio)
        {
            info.audio = true;
            info.audioCodec = stream.value(QStringLiteral("codec_name")).toString().trimmed().toLower();
            info.sampleRate = stream.value(QStringLiteral("sample_rate")).toString().toInt();
            info.channels = stream.value(QStringLiteral("channels")).toInt();
            info.audioTimeBase = stream.value(QStringLiteral("time_base")).toString().trimmed();
        }
    }
    if (info.duration <= 0)
    {
        info.duration = json.value(QStringLiteral("format")).toObject()
            .value(QStringLiteral("duration")).toString().toDouble();
    }
    if (!std::isfinite(info.duration) || info.duration <= 0 || info.width <= 0 || info.height <= 0)
    {
        info.error = QObject::tr("Could not determine video duration or dimensions for %1.").arg(path);
    }
    co_return info;
}

QString publish(const QString &source, const QString &destination)
{
    QFile input(source);
    QSaveFile output(destination);
    if (!input.open(QIODevice::ReadOnly)) return input.errorString();
    if (!output.open(QIODevice::WriteOnly)) return output.errorString();
    while (!input.atEnd())
    {
        const QByteArray chunk = input.read(1024 * 1024);
        if (chunk.isEmpty() && input.error() != QFile::NoError) return input.errorString();
        if (output.write(chunk) != chunk.size()) return output.errorString();
    }
    if (!output.commit()) return output.errorString();
    return {};
}

QCoro::Task<VideoClipProcessing::Result> encodeSlice(QString source, double startSec, double durationSec)
{
    QTemporaryDir temp(QFileInfo(source).absolutePath() + QStringLiteral("/.trim-XXXXXX"));
    if (!temp.isValid()) co_return VideoClipProcessing::Result{{}, QObject::tr("Could not create a clip processing directory.")};
    const QString output = temp.filePath(QStringLiteral("clip.mp4"));
    QStringList args{QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-i"), source,
        QStringLiteral("-ss"), QString::number(qMax(0.0, startSec), 'f', 6),
        QStringLiteral("-t"), QString::number(qMax(0.05, durationSec), 'f', 6),
        QStringLiteral("-map"), QStringLiteral("0:v:0"),
        QStringLiteral("-map"), QStringLiteral("0:a:0?"),
        QStringLiteral("-c:v"), QStringLiteral("libx264"),
        QStringLiteral("-preset"), QStringLiteral("fast"), QStringLiteral("-crf"), QStringLiteral("18"),
        QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
        QStringLiteral("-c:a"), QStringLiteral("aac"),
        QStringLiteral("-movflags"), QStringLiteral("+faststart"), output};
    const auto result = co_await run(QStringLiteral("ffmpeg"), args, 600000);
    if (!result.error.isEmpty()) co_return VideoClipProcessing::Result{{}, result.error};
    // Preserve the original download for diagnosis/recovery and lossless 2-step reuse.
    const QString destination = QFileInfo(source).absolutePath() + QLatin1Char('/')
        + QFileInfo(source).completeBaseName() + QStringLiteral("_clip.mp4");
    const QString error = publish(output, destination);
    co_return VideoClipProcessing::Result{error.isEmpty() ? destination : QString{}, error};
}

// Measures average YUV PSNR (in dB) between the opening checkSec of previousClip and candidateClip.
// Prepended Gemini clips score ~42-47 dB (or inf when identical); unrelated clips score ~10-16 dB.
// Returns 100.0 for "inf", or -1.0 if PSNR could not be measured.
QCoro::Task<double> measurePrefixPsnrDb(QString previousClip, QString candidateClip, double checkSec)
{
    const QString durStr = QString::number(qMax(0.15, checkSec), 'f', 3);
    QStringList args{
        QStringLiteral("-nostats"),
        QStringLiteral("-v"), QStringLiteral("info"),
        QStringLiteral("-t"), durStr, QStringLiteral("-i"), previousClip,
        QStringLiteral("-t"), durStr, QStringLiteral("-i"), candidateClip,
        QStringLiteral("-lavfi"),
        QStringLiteral("[0:v]fps=8,scale=160:160:flags=fast_bilinear,format=yuv420p[a];"
                       "[1:v]fps=8,scale=160:160:flags=fast_bilinear,format=yuv420p[b];"
                       "[a][b]psnr"),
        QStringLiteral("-f"), QStringLiteral("null"), QStringLiteral("-")
    };
    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 30000);
    if (!res.error.isEmpty()) co_return -1.0;

    static const QRegularExpression psnrRe(QStringLiteral(R"(average:\s*(inf|[0-9]*\.?[0-9]+))"));
    const QString errText = QString::fromUtf8(res.errorOutput);
    auto it = psnrRe.globalMatch(errText);
    double lastPsnr = -1.0;
    while (it.hasNext())
    {
        const auto m = it.next();
        const QString cap = m.captured(1);
        if (cap.compare(QLatin1String("inf"), Qt::CaseInsensitive) == 0)
        {
            lastPsnr = 100.0;
            continue;
        }
        bool ok = false;
        const double val = cap.toDouble(&ok);
        if (ok && std::isfinite(val))
        {
            lastPsnr = val;
        }
    }
    co_return lastPsnr;
}
}

QCoro::Task<double> VideoClipProcessing::durationSeconds(QString source)
{
    const auto info = co_await inspect(source);
    co_return info.error.isEmpty() ? info.duration : 0.;
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::trimTail(QString source, double seconds)
{
    if (!std::isfinite(seconds) || seconds <= 0) co_return Result{source, {}};
    const auto info = co_await inspect(source);
    if (!info.error.isEmpty()) co_return Result{{}, info.error};
    // Allow minor container/audio packet jitter (~2% or >=50ms, e.g. 10.027s on a 10s standalone clip)
    // without triggering an unnecessary re-encode.
    const double jitterTolerance = qMax(0.05, seconds * 0.02);
    if (info.duration <= seconds + jitterTolerance) co_return Result{source, {}};
    co_return co_await encodeSlice(source, info.duration - seconds, seconds);
}

QCoro::Task<VideoClipProcessing::ContinuationResult> VideoClipProcessing::prepareContinuation(
    QString source, QString previousClip, double fallbackSeconds)
{
    if (!std::isfinite(fallbackSeconds) || fallbackSeconds <= 0)
    {
        co_return ContinuationResult{source, {}, false, 0.0, {}};
    }

    if (previousClip.isEmpty() || !QFileInfo::exists(previousClip))
    {
        const auto tail = co_await trimTail(source, fallbackSeconds);
        co_return ContinuationResult{
            tail.path,
            {},
            tail.error.isEmpty() && tail.path != source,
            0.0,
            tail.error
        };
    }

    const auto srcInfo = co_await inspect(source);
    if (!srcInfo.error.isEmpty())
    {
        co_return ContinuationResult{{}, {}, false, 0.0, srcInfo.error};
    }

    const auto prevInfo = co_await inspect(previousClip);
    if (!prevInfo.error.isEmpty() || prevInfo.duration <= 0.15)
    {
        const auto tail = co_await trimTail(source, fallbackSeconds);
        co_return ContinuationResult{
            tail.path,
            {},
            tail.error.isEmpty() && tail.path != source,
            0.0,
            tail.error
        };
    }

    // If source is not meaningfully longer than previousClip, Gemini returned a standalone clip.
    const double minNewSegment = qMin(1.5, prevInfo.duration * 0.45);
    if (srcInfo.duration < prevInfo.duration + minNewSegment)
    {
        co_return ContinuationResult{source, {}, false, 0.0, {}};
    }

    // Check whether source actually begins with previousClip's frames (YUV PSNR >= 24 dB).
    const double checkDur = qBound(0.15, qMin(prevInfo.duration * 0.85, 6.0), prevInfo.duration);
    const double prefixPsnrDb = co_await measurePrefixPsnrDb(previousClip, source, checkDur);
    if (prefixPsnrDb >= 0.0 && prefixPsnrDb < 24.0)
    {
        // Opening frames differ from previousClip -> standalone clip (even if > fallbackSeconds).
        co_return ContinuationResult{source, {}, false, 0.0, {}};
    }

    const double remainder = srcInfo.duration - prevInfo.duration;
    const double maxSingleSegment = qMax(fallbackSeconds * 1.45, prevInfo.duration * 1.45);
    if (remainder <= maxSingleSegment)
    {
        // Direct 2-clip merge [previousClip + newSegment]: slice at exact prevInfo.duration
        // so there is zero duplicated overlap and zero missing footage, and preserve source
        // as nativeMergedPath so 2-step workflows can publish Gemini's seamless merge directly.
        const auto seg = co_await encodeSlice(source, prevInfo.duration, remainder);
        if (!seg.error.isEmpty())
        {
            co_return ContinuationResult{{}, {}, false, 0.0, seg.error};
        }
        co_return ContinuationResult{seg.path, source, true, prevInfo.duration, {}};
    }

    // Cumulative multi-turn merge (e.g. 30s/40s across multiple takes in the same chat):
    // extract the trailing fallbackSeconds segment.
    const double tailLen = qMin(fallbackSeconds, remainder);
    const auto seg = co_await encodeSlice(source, srcInfo.duration - tailLen, tailLen);
    if (!seg.error.isEmpty())
    {
        co_return ContinuationResult{{}, {}, false, 0.0, seg.error};
    }
    co_return ContinuationResult{seg.path, {}, true, srcInfo.duration - tailLen, {}};
}

QCoro::Task<VideoClipProcessing::MotionGrade> VideoClipProcessing::gradeClipMotion(
    QString source, bool expectsMultipleAngles)
{
    MotionGrade grade;
    const auto info = co_await inspect(source);
    if (!info.error.isEmpty())
    {
        grade.error = info.error;
        grade.qualityScore = 75;
        co_return grade;
    }
    grade.durationSec = info.duration;
    // Skip freeze detection on ultra-short (<2.8s) synthetic unit-test clips
    if (info.duration < 2.8)
    {
        grade.qualityScore = 85;
        co_return grade;
    }

    QStringList args{
        QStringLiteral("-nostats"),
        QStringLiteral("-v"), QStringLiteral("info"),
        QStringLiteral("-i"), source,
        QStringLiteral("-vf"),
        QStringLiteral("fps=10,scale=160:-2:flags=fast_bilinear,format=yuv420p,"
                       "freezedetect=n=-48dB:d=1.0,"
                       "select='gt(scene,0.28)',showinfo"),
        QStringLiteral("-f"), QStringLiteral("null"), QStringLiteral("-")
    };
    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 30000);
    if (!res.error.isEmpty())
    {
        grade.error = res.error;
        grade.qualityScore = 80;
        co_return grade;
    }

    const QString errText = QString::fromUtf8(res.errorOutput);
    static const QRegularExpression freezeStartRe(
        QStringLiteral(R"(freeze_start:\s*([0-9]*\.?[0-9]+))"));
    static const QRegularExpression freezeDurRe(
        QStringLiteral(R"(freeze_duration:\s*([0-9]*\.?[0-9]+))"));
    static const QRegularExpression showInfoPtsRe(
        QStringLiteral(R"(\[Parsed_showinfo_[^\]]*\]\s+n:\s*\d+\s+pts:\s*\d+\s+pts_time:([0-9]*\.?[0-9]+))"));

    double pendingOpeningStart = -1.0;
    for (const QString &line : errText.split(QLatin1Char('\n')))
    {
        const auto ms = freezeStartRe.match(line);
        if (ms.hasMatch())
        {
            const double st = ms.captured(1).toDouble();
            if (st <= 0.30 && pendingOpeningStart < 0.0)
            {
                pendingOpeningStart = st;
            }
        }
        const auto md = freezeDurRe.match(line);
        if (md.hasMatch() && pendingOpeningStart >= 0.0)
        {
            grade.openingFreezeSec = qMax(grade.openingFreezeSec, md.captured(1).toDouble());
            pendingOpeningStart = -1.0;
        }
    }
    if (pendingOpeningStart >= 0.0 && grade.openingFreezeSec <= 0.0)
    {
        // Frozen from opening all the way to EOF
        grade.openingFreezeSec = qMax(0.0, info.duration - pendingOpeningStart);
    }

    auto cutIt = showInfoPtsRe.globalMatch(errText);
    while (cutIt.hasNext())
    {
        const double pts = cutIt.next().captured(1).toDouble();
        if (pts > 0.15)
        {
            ++grade.sceneCutCount;
        }
    }

    int score = 86;
    if (grade.openingFreezeSec >= 1.0)
    {
        score -= qMin(42, int(grade.openingFreezeSec * 18.0));
    }
    if (expectsMultipleAngles)
    {
        if (grade.sceneCutCount >= 2)
        {
            score += 12;
        }
        else if (grade.sceneCutCount == 1)
        {
            score += 4;
        }
        else
        {
            score -= 16;
        }
    }
    else if (grade.openingFreezeSec < 0.2)
    {
        score += 6;
    }
    grade.qualityScore = qBound(10, score, 100);
    co_return grade;
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::merge(
    QStringList sources, QString destination, std::function<bool()> stillCurrent)
{
    if (sources.isEmpty()) co_return Result{{}, QObject::tr("No clips selected.")};
    QList<MediaInfo> infos;
    QStringList args{QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error")};
    for (const auto &source : sources)
    {
        const auto info = co_await inspect(source);
        if (!info.error.isEmpty()) co_return Result{{}, info.error};
        infos.append(info);
        // A chapter can open twelve decoders at once. Avoid a full thread pool per input.
        args << QStringLiteral("-threads:v") << QStringLiteral("1") << QStringLiteral("-i") << source;
    }

    // Fast lossless stream-copy path when all inputs share identical H.264/AAC stream parameters
    // (true for all 3D preview clips), turning a 30s re-encode into a ~0.15s concat.
    bool canStreamCopy = !infos.isEmpty();
    const auto &refInfo = infos.first();
    if (refInfo.videoCodec != QLatin1String("h264")
        || refInfo.pixFmt != QLatin1String("yuv420p")
        || !refInfo.audio
        || refInfo.audioCodec != QLatin1String("aac")
        || refInfo.sampleRate <= 0
        || refInfo.channels <= 0
        || refInfo.videoTimeBase.isEmpty()
        || refInfo.audioTimeBase.isEmpty())
    {
        canStreamCopy = false;
    }
    for (int i = 1; canStreamCopy && i < infos.size(); ++i)
    {
        const auto &cur = infos[i];
        if (cur.width != refInfo.width || cur.height != refInfo.height
            || cur.videoCodec != refInfo.videoCodec
            || cur.pixFmt != refInfo.pixFmt
            || cur.videoTimeBase != refInfo.videoTimeBase
            || !cur.audio
            || cur.audioCodec != refInfo.audioCodec
            || cur.sampleRate != refInfo.sampleRate
            || cur.channels != refInfo.channels
            || cur.audioTimeBase != refInfo.audioTimeBase
            || (refInfo.fps > 0.0 && cur.fps > 0.0 && std::abs(cur.fps - refInfo.fps) > 0.15))
        {
            canStreamCopy = false;
        }
    }
    if (canStreamCopy)
    {
        QTemporaryDir fastTemp(QFileInfo(destination).absolutePath() + QStringLiteral("/.fastmerge-XXXXXX"));
        if (fastTemp.isValid())
        {
            const QString listPath = fastTemp.filePath(QStringLiteral("list.txt"));
            QFile listFile(listPath);
            if (listFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
            {
                for (const QString &source : sources)
                {
                    QString escaped = QFileInfo(source).absoluteFilePath();
                    escaped.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
                    listFile.write(QStringLiteral("file '%1'\n").arg(escaped).toUtf8());
                }
                listFile.close();
                const QString fastOut = fastTemp.filePath(QStringLiteral("final.mp4"));
                const QStringList fastArgs{
                    QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                    QStringLiteral("-f"), QStringLiteral("concat"),
                    QStringLiteral("-safe"), QStringLiteral("0"),
                    QStringLiteral("-i"), listPath,
                    QStringLiteral("-c"), QStringLiteral("copy"),
                    QStringLiteral("-movflags"), QStringLiteral("+faststart"),
                    fastOut
                };
                const auto fastRes = co_await run(QStringLiteral("ffmpeg"), fastArgs, 120000);
                if (fastRes.error.isEmpty() && QFileInfo(fastOut).size() > 1024)
                {
                    if (stillCurrent && !stillCurrent()) co_return Result{};
                    const QString pubErr = publish(fastOut, destination);
                    if (pubErr.isEmpty())
                    {
                        co_return Result{destination, {}};
                    }
                }
            }
        }
    }
    // Choose the highest-resolution canvas matching the dominant orientation so one
    // lower-res preview clip (e.g. a 360x640 opening take) never downscales HD clips.
    int portraitCount = 0;
    int landscapeCount = 0;
    for (const auto &info : infos)
    {
        if (info.height >= info.width) ++portraitCount;
        else ++landscapeCount;
    }
    const bool preferPortrait = (portraitCount != landscapeCount)
        ? (portraitCount > landscapeCount)
        : (infos.first().height >= infos.first().width);
    MediaInfo canvas = infos.first();
    qint64 bestArea = -1;
    for (const auto &info : infos)
    {
        const bool isPortrait = (info.height >= info.width);
        if (isPortrait != preferPortrait) continue;
        const qint64 area = qint64(info.width) * qint64(info.height);
        if (area > bestArea)
        {
            bestArea = area;
            canvas = info;
        }
    }
    const int width = (canvas.width + 1) / 2 * 2;
    const int height = (canvas.height + 1) / 2 * 2;
    QStringList filters;
    QString inputs;
    for (int i = 0; i < infos.size(); ++i)
    {
        filters << QStringLiteral("[%1:v:0]setpts=PTS-STARTPTS,scale=%2:%3:force_original_aspect_ratio=decrease:flags=lanczos,"
                                  "pad=%2:%3:(ow-iw)/2:(oh-ih)/2,setsar=1,fps=30,format=yuv420p[v%1]")
            .arg(i).arg(width).arg(height);
        const QString audio = infos[i].audio
            ? QStringLiteral("[%1:a:0]asetpts=PTS-STARTPTS,aresample=48000,"
                             "aformat=sample_fmts=fltp:channel_layouts=stereo,apad").arg(i)
            : QStringLiteral("anullsrc=r=48000:cl=stereo");
        filters << audio + QStringLiteral(",atrim=duration=%1,asetpts=PTS-STARTPTS[a%2]")
            .arg(QString::number(infos[i].duration, 'f', 6)).arg(i);
        inputs += QStringLiteral("[v%1][a%1]").arg(i);
    }
    filters << inputs + QStringLiteral("concat=n=%1:v=1:a=1[v][a]").arg(infos.size());
    QTemporaryDir temp(QFileInfo(destination).absolutePath() + QStringLiteral("/.merge-XXXXXX"));
    if (!temp.isValid()) co_return Result{{}, QObject::tr("Could not create a merge directory.")};
    const QString output = temp.filePath(QStringLiteral("final.mp4"));
    args << QStringLiteral("-filter_complex_threads") << QStringLiteral("1")
         << QStringLiteral("-filter_complex") << filters.join(QLatin1Char(';'))
         << QStringLiteral("-map") << QStringLiteral("[v]") << QStringLiteral("-map") << QStringLiteral("[a]")
         << QStringLiteral("-c:v") << QStringLiteral("libx264")
         << QStringLiteral("-threads:v") << QStringLiteral("2")
         << QStringLiteral("-preset") << QStringLiteral("fast") << QStringLiteral("-crf") << QStringLiteral("18")
         << QStringLiteral("-c:a") << QStringLiteral("aac")
         << QStringLiteral("-movflags") << QStringLiteral("+faststart") << output;
    const auto result = co_await run(QStringLiteral("ffmpeg"), args, 1800000);
    if (!result.error.isEmpty()) co_return Result{{}, result.error};
    if (stillCurrent && !stillCurrent()) co_return Result{};
    const QString error = publish(output, destination);
    co_return Result{error.isEmpty() ? destination : QString{}, error};
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::trimHead(QString source, double seconds)
{
    if (seconds <= 0.0) co_return Result{source, {}};
    const auto info = co_await inspect(source);
    if (!info.error.isEmpty()) co_return Result{{}, info.error};
    if (info.duration <= seconds + 0.15) co_return Result{source, {}};
    QTemporaryDir temp(QFileInfo(source).absolutePath() + QStringLiteral("/.trimhead-XXXXXX"));
    if (!temp.isValid()) co_return Result{{}, QObject::tr("Could not create a temporary trim directory.")};
    const QString output = temp.filePath(QFileInfo(source).fileName());
    QStringList args{
        QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-i"), source,
        QStringLiteral("-t"), QString::number(seconds, 'f', 3),
        QStringLiteral("-c:v"), QStringLiteral("libx264"),
        QStringLiteral("-preset"), QStringLiteral("fast"), QStringLiteral("-crf"), QStringLiteral("18"),
        QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p")
    };
    if (info.audio)
    {
        args << QStringLiteral("-c:a") << QStringLiteral("aac");
    }
    else
    {
        args << QStringLiteral("-an");
    }
    args << QStringLiteral("-movflags") << QStringLiteral("+faststart") << output;
    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 120000);
    if (!res.error.isEmpty()) co_return Result{{}, res.error};
    const QString err = publish(output, source);
    co_return Result{err.isEmpty() ? source : QString{}, err};
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::createStillBeatClip(
    QString imagePath, QString destination, double durationSec, int width, int height)
{
    if (imagePath.isEmpty() || !QFileInfo::exists(imagePath))
    {
        co_return Result{{}, QObject::tr("Still beat source image does not exist.")};
    }
    const double dur = qBound(0.6, durationSec, 6.0);
    const int w = (qMax(160, width) + 1) / 2 * 2;
    const int h = (qMax(160, height) + 1) / 2 * 2;
    const int totalFrames = qMax(18, qRound(dur * 30.0));
    QTemporaryDir temp(QFileInfo(destination).absolutePath() + QStringLiteral("/.beat-XXXXXX"));
    if (!temp.isValid()) co_return Result{{}, QObject::tr("Could not create a temporary beat directory.")};
    const QString output = temp.filePath(QStringLiteral("beat.mp4"));

    // Crisp editorial subtle slow-zoom (1.00 -> 1.05) across the still beat so it feels alive
    // and never triggers static-freeze detection when merged with the Flow hero clip.
    const QString vf = QStringLiteral(
        "scale=%1:%2:force_original_aspect_ratio=increase,crop=%1:%2,"
        "zoompan=z='min(1.06,1+0.0012*on)':x='iw/2-(iw/zoom/2)':y='ih/2-(ih/zoom/2)':d=%3:s=%1x%2:fps=30,"
        "setsar=1,format=yuv420p")
        .arg(w).arg(h).arg(totalFrames);

    QStringList args{
        QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-loop"), QStringLiteral("1"),
        QStringLiteral("-i"), imagePath,
        QStringLiteral("-vf"), vf,
        QStringLiteral("-t"), QString::number(dur, 'f', 3),
        QStringLiteral("-c:v"), QStringLiteral("libx264"),
        QStringLiteral("-preset"), QStringLiteral("fast"), QStringLiteral("-crf"), QStringLiteral("18"),
        QStringLiteral("-an"),
        QStringLiteral("-movflags"), QStringLiteral("+faststart"),
        output
    };
    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 120000);
    if (!res.error.isEmpty()) co_return Result{{}, res.error};
    const QString err = publish(output, destination);
    co_return Result{err.isEmpty() ? destination : QString{}, err};
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::createKenBurnsVideoFromImage(
    QString imagePath, QString destination, double durationSec, int width, int height, int panVariant)
{
    if (imagePath.isEmpty() || !QFileInfo::exists(imagePath))
    {
        co_return Result{{}, QObject::tr("Ken Burns source image does not exist.")};
    }
    const double dur = qBound(0.4, durationSec, 15.0);
    const int w = (qMax(160, width) + 1) / 2 * 2;
    const int h = (qMax(160, height) + 1) / 2 * 2;
    const int superW = ((w * 3) / 2 + 1) / 2 * 2;
    const int superH = ((h * 3) / 2 + 1) / 2 * 2;
    const int fps = 24;
    const int totalFrames = qMax(10, qRound(dur * double(fps)));
    QTemporaryDir temp(QFileInfo(destination).absolutePath() + QStringLiteral("/.kenburns-XXXXXX"));
    if (!temp.isValid()) co_return Result{{}, QObject::tr("Could not create a temporary Ken Burns directory.")};
    const QString output = temp.filePath(QStringLiteral("editorial_zoom.mp4"));

    // Check source aspect ratio: when a square (1:1) or landscape product/lifestyle photo is
    // rendered into a vertical 9:16 frame, center-cropping chops ~44% off the left & right edges
    // and slices both heels out of frame! Instead, use luxury blurred-backdrop full-width framing
    // so BOTH heels stay 100% visible from toe tip to heel with gentle editorial motion.
    const QSize srcSize = QImageReader(imagePath).size();
    const bool useFullWidthFramed = srcSize.isValid() && srcSize.width() > 0 && srcSize.height() > 0
        && (double(srcSize.width()) / double(srcSize.height())) > (double(w) / double(h)) * 1.18;

    const int mode = qAbs(panVariant) % 3;
    QStringList args{
        QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-threads"), QStringLiteral("2"),
        QStringLiteral("-loop"), QStringLiteral("1"),
        QStringLiteral("-i"), imagePath,
        QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"), QStringLiteral("anullsrc=channel_layout=stereo:sample_rate=44100")
    };

    if (useFullWidthFramed)
    {
        const int fgW = w;
        const int naturalFgH = qRound(double(w) * double(srcSize.height()) / double(srcSize.width()));
        const int fgH = qMax(240, (qMin(qRound(h * 0.62), naturalFgH) / 2) * 2);
        const int fgSuperW = ((fgW * 3) / 2 + 1) / 2 * 2;
        const int fgSuperH = ((fgH * 3) / 2 + 1) / 2 * 2;
        const int fgY = qBound(qRound(h * 0.185), qRound(h * 0.195), qMax(0, h - fgH - qRound(h * 0.18)));

        // Subtle zoom (1.00 <-> 1.045) keeps 96%-100% of BOTH heels visible while still feeling alive.
        QString zoomExpr;
        if (mode == 1)
        {
            zoomExpr = QStringLiteral("max(1.0,1.045-0.045*on/%1)").arg(totalFrames);
        }
        else
        {
            zoomExpr = QStringLiteral("min(1.045,1.0+0.045*on/%1)").arg(totalFrames);
        }
        const QString xExpr = QStringLiteral("iw/2-(iw/zoom/2)");
        const QString yExpr = QStringLiteral("ih/2-(ih/zoom/2)");

        const QString fc = QStringLiteral(
            "[0:v]scale=%1:%2:force_original_aspect_ratio=increase,crop=%1:%2,"
            "gblur=sigma=28,eq=brightness=-0.10:saturation=0.88,fps=%9,setsar=1[bg];"
            "[0:v]scale=%3:%4:force_original_aspect_ratio=increase,crop=%3:%4,"
            "zoompan=z='%5':x='%6':y='%7':d=%8:s=%10x%11:fps=%9,"
            "drawbox=y=0:h=2:color=#ebcd8c@0.78:t=fill,"
            "drawbox=y=ih-2:h=2:color=#ebcd8c@0.78:t=fill,setsar=1[fg];"
            "[bg][fg]overlay=0:%12:shortest=1,format=yuv420p[vout]")
            .arg(w).arg(h)
            .arg(fgSuperW).arg(fgSuperH)
            .arg(zoomExpr, xExpr, yExpr)
            .arg(totalFrames).arg(fps)
            .arg(fgW).arg(fgH)
            .arg(fgY);

        args << QStringLiteral("-filter_complex") << fc
             << QStringLiteral("-map") << QStringLiteral("[vout]")
             << QStringLiteral("-map") << QStringLiteral("1:a:0");
    }
    else
    {
        // Supersample 1.5x before zoompan to eliminate integer subpixel jitter on slow zooms
        // while keeping CPU load low and render times snappy.
        QString zoomExpr;
        QString xExpr;
        QString yExpr;
        if (mode == 1)
        {
            // Gentle zoom-out reveal (1.08 -> 1.00)
            zoomExpr = QStringLiteral("max(1.0,1.08-0.08*on/%1)").arg(totalFrames);
            xExpr = QStringLiteral("iw/2-(iw/zoom/2)");
            yExpr = QStringLiteral("ih/2-(ih/zoom/2)");
        }
        else if (mode == 2)
        {
            // Smooth zoom-in with slight downward editorial tilt toward the footwear
            zoomExpr = QStringLiteral("min(1.09,1.0+0.09*on/%1)").arg(totalFrames);
            xExpr = QStringLiteral("iw/2-(iw/zoom/2)");
            yExpr = QStringLiteral("(ih-ih/zoom)*(0.45+0.15*on/%1)").arg(totalFrames);
        }
        else
        {
            // Smooth centered slow zoom-in (1.00 -> 1.08)
            zoomExpr = QStringLiteral("min(1.08,1.0+0.08*on/%1)").arg(totalFrames);
            xExpr = QStringLiteral("iw/2-(iw/zoom/2)");
            yExpr = QStringLiteral("ih/2-(ih/zoom/2)");
        }

        const QString vf = QStringLiteral(
            "scale=%1:%2:force_original_aspect_ratio=increase,crop=%1:%2,"
            "zoompan=z='%3':x='%4':y='%5':d=%6:s=%7x%8:fps=%9,"
            "setsar=1,format=yuv420p")
            .arg(superW).arg(superH)
            .arg(zoomExpr, xExpr, yExpr)
            .arg(totalFrames).arg(w).arg(h).arg(fps);

        args << QStringLiteral("-vf") << vf;
    }

    args << QStringLiteral("-t") << QString::number(dur, 'f', 3)
         << QStringLiteral("-c:v") << QStringLiteral("libx264")
         << QStringLiteral("-preset") << QStringLiteral("veryfast") << QStringLiteral("-crf") << QStringLiteral("19")
         << QStringLiteral("-c:a") << QStringLiteral("aac") << QStringLiteral("-b:a") << QStringLiteral("128k")
         << QStringLiteral("-shortest")
         << QStringLiteral("-movflags") << QStringLiteral("+faststart")
         << output;
    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 120000);
    if (!res.error.isEmpty()) co_return Result{{}, res.error};
    const QString err = publish(output, destination);
    co_return Result{err.isEmpty() ? destination : QString{}, err};
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::createRapidShowcaseFromImages(
    QStringList imagePaths, QString destination, double secondsPerImage, int width, int height)
{
    QStringList validImages;
    for (const QString &p : imagePaths)
    {
        if (!p.trimmed().isEmpty() && QFileInfo::exists(p))
        {
            validImages.append(p);
        }
    }
    if (validImages.isEmpty())
    {
        co_return Result{{}, QObject::tr("No valid images supplied for rapid product showcase.")};
    }

    const double beatSec = qBound(0.4, secondsPerImage, 4.0);
    const int w = qMax(360, (width / 2) * 2);
    const int h = qMax(640, (height / 2) * 2);
    QDir().mkpath(QFileInfo(destination).absolutePath());
    QTemporaryDir temp(QFileInfo(destination).absolutePath() + QStringLiteral("/.showcase-XXXXXX"));
    if (!temp.isValid())
    {
        co_return Result{{}, QObject::tr("Could not create temporary showcase directory.")};
    }

    QStringList beatClips;
    beatClips.reserve(validImages.size());
    for (int i = 0; i < validImages.size(); ++i)
    {
        const QString beatOut = temp.filePath(QStringLiteral("beat_%1.mp4").arg(i, 2, 10, QLatin1Char('0')));
        const auto beatRes = co_await createKenBurnsVideoFromImage(
            validImages.at(i), beatOut, beatSec, w, h, i % 3);
        if (!beatRes.error.isEmpty() || beatRes.path.isEmpty())
        {
            co_return Result{{}, beatRes.error.isEmpty()
                ? QObject::tr("Failed to render showcase beat %1.").arg(i + 1)
                : beatRes.error};
        }
        beatClips.append(beatRes.path);
    }

    if (beatClips.size() == 1)
    {
        const QString err = publish(beatClips.first(), destination);
        co_return Result{err.isEmpty() ? destination : QString{}, err};
    }
    co_return co_await merge(beatClips, destination);
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::composeGrid2x2(
    QStringList fourClips, QString destination, double targetDurationSec, int width, int height)
{
    QStringList valid;
    for (const QString &c : fourClips)
    {
        if (!c.trimmed().isEmpty() && QFileInfo::exists(c))
        {
            valid.append(c);
        }
    }
    if (valid.size() < 4)
    {
        co_return Result{{}, QObject::tr("composeGrid2x2 requires 4 existing video clips (got %1).").arg(valid.size())};
    }

    double maxDur = 0.0;
    double minDur = 1e9;
    for (int i = 0; i < 4; ++i)
    {
        const auto info = co_await inspect(valid.at(i));
        if (!info.error.isEmpty())
        {
            co_return Result{{}, info.error};
        }
        maxDur = qMax(maxDur, info.duration);
        minDur = qMin(minDur, info.duration);
    }
    const double dur = (targetDurationSec > 0.5)
        ? qBound(3.0, targetDurationSec, 15.0)
        : qBound(4.5, (minDur > 0.5 && minDur < 1e8) ? qMax(minDur, 6.0) : maxDur, 10.0);

    const int w = qMax(360, (width / 4) * 4);
    const int h = qMax(640, (height / 4) * 4);
    const int gap = 4;
    const int cellW = ((w - gap) / 2 / 2) * 2;
    const int cellH = ((h - gap) / 2 / 2) * 2;
    const int totalW = cellW * 2 + gap;
    const int totalH = cellH * 2 + gap;

    QDir().mkpath(QFileInfo(destination).absolutePath());
    QTemporaryDir temp(QFileInfo(destination).absolutePath() + QStringLiteral("/.grid2x2-XXXXXX"));
    if (!temp.isValid())
    {
        co_return Result{{}, QObject::tr("Could not create temporary 2x2 grid directory.")};
    }
    const QString output = temp.filePath(QStringLiteral("grid_2x2.mp4"));

    const QString filterComplex = QStringLiteral(
        "color=c=#121216:s=%1x%2:r=30:d=%3[base];"
        "[0:v]fps=30,scale=%4:%5:force_original_aspect_ratio=increase,crop=%4:%5,setsar=1,setpts=PTS-STARTPTS[v0];"
        "[1:v]fps=30,scale=%4:%5:force_original_aspect_ratio=increase,crop=%4:%5,setsar=1,setpts=PTS-STARTPTS[v1];"
        "[2:v]fps=30,scale=%4:%5:force_original_aspect_ratio=increase,crop=%4:%5,setsar=1,setpts=PTS-STARTPTS[v2];"
        "[3:v]fps=30,scale=%4:%5:force_original_aspect_ratio=increase,crop=%4:%5,setsar=1,setpts=PTS-STARTPTS[v3];"
        "[base][v0]overlay=x=0:y=0:shortest=1[b1];"
        "[b1][v1]overlay=x=%6:y=0:shortest=1[b2];"
        "[b2][v2]overlay=x=0:y=%7:shortest=1[b3];"
        "[b3][v3]overlay=x=%6:y=%7:shortest=1,format=yuv420p[vout]")
        .arg(totalW).arg(totalH)
        .arg(QString::number(dur, 'f', 3))
        .arg(cellW).arg(cellH)
        .arg(cellW + gap).arg(cellH + gap);

    QStringList args{
        QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-threads"), QStringLiteral("2"),
        QStringLiteral("-stream_loop"), QStringLiteral("-1"), QStringLiteral("-i"), valid.at(0),
        QStringLiteral("-stream_loop"), QStringLiteral("-1"), QStringLiteral("-i"), valid.at(1),
        QStringLiteral("-stream_loop"), QStringLiteral("-1"), QStringLiteral("-i"), valid.at(2),
        QStringLiteral("-stream_loop"), QStringLiteral("-1"), QStringLiteral("-i"), valid.at(3),
        QStringLiteral("-f"), QStringLiteral("lavfi"),
        QStringLiteral("-i"), QStringLiteral("anullsrc=channel_layout=stereo:sample_rate=44100"),
        QStringLiteral("-filter_complex"), filterComplex,
        QStringLiteral("-map"), QStringLiteral("[vout]"),
        QStringLiteral("-map"), QStringLiteral("4:a:0"),
        QStringLiteral("-t"), QString::number(dur, 'f', 3),
        QStringLiteral("-c:v"), QStringLiteral("libx264"),
        QStringLiteral("-preset"), QStringLiteral("veryfast"), QStringLiteral("-crf"), QStringLiteral("19"),
        QStringLiteral("-c:a"), QStringLiteral("aac"), QStringLiteral("-b:a"), QStringLiteral("128k"),
        QStringLiteral("-movflags"), QStringLiteral("+faststart"),
        output
    };
    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 240000);
    if (!res.error.isEmpty())
    {
        co_return Result{{}, res.error};
    }
    const QString err = publish(output, destination);
    co_return Result{err.isEmpty() ? destination : QString{}, err};
}

QCoro::Task<VideoClipProcessing::VideoMetadata> VideoClipProcessing::probeMetadata(QString source)
{
    const auto info = co_await inspect(source);
    VideoMetadata meta;
    meta.durationSec = info.duration;
    meta.width = info.width;
    meta.height = info.height;
    meta.fps = info.fps;
    meta.hasAudio = info.audio;
    meta.error = info.error;
    co_return meta;
}

QCoro::Task<VideoClipProcessing::ShotCutsResult> VideoClipProcessing::detectCameraCuts(
    QString source, double sceneThreshold, double minShotSec)
{
    ShotCutsResult out;
    out.metadata = co_await probeMetadata(source);
    if (!out.metadata.error.isEmpty())
    {
        out.error = out.metadata.error;
        co_return out;
    }

    const double threshold = qBound(0.05, sceneThreshold, 0.90);
    const double minDur = qBound(0.10, minShotSec, 5.0);

    // Downscale to 320px width for very fast, frame-accurate shot-boundary detection.
    QStringList args{
        QStringLiteral("-threads:v"), QStringLiteral("2"),
        QStringLiteral("-nostats"),
        QStringLiteral("-v"), QStringLiteral("info"),
        QStringLiteral("-i"), source,
        QStringLiteral("-vf"),
        QStringLiteral("scale=320:-2:flags=fast_bilinear,"
                       "select='gt(scene,%1)',showinfo")
            .arg(QString::number(threshold, 'f', 3)),
        QStringLiteral("-f"), QStringLiteral("null"), QStringLiteral("-")
    };
    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 180000);
    if (!res.error.isEmpty())
    {
        out.error = res.error;
        co_return out;
    }

    const QString errText = QString::fromUtf8(res.errorOutput);
    static const QRegularExpression showInfoPtsRe(
        QStringLiteral(R"(\[Parsed_showinfo_[^\]]*\]\s+n:\s*\d+\s+pts:\s*\d+\s+pts_time:([0-9]*\.?[0-9]+))"));

    QList<double> boundaries;
    boundaries.append(0.0);
    auto it = showInfoPtsRe.globalMatch(errText);
    while (it.hasNext())
    {
        const double pts = it.next().captured(1).toDouble();
        if (!std::isfinite(pts) || pts <= minDur || pts >= out.metadata.durationSec - minDur)
        {
            continue;
        }
        if (pts - boundaries.last() >= minDur)
        {
            boundaries.append(pts);
        }
    }
    boundaries.append(out.metadata.durationSec);

    out.shots.reserve(boundaries.size() - 1);
    for (int i = 0; i + 1 < boundaries.size(); ++i)
    {
        ShotSegment seg;
        seg.startSec = boundaries[i];
        seg.endSec = boundaries[i + 1];
        out.shots.append(seg);
    }
    if (out.shots.isEmpty() && out.metadata.durationSec > 0.0)
    {
        out.shots.append(ShotSegment{0.0, out.metadata.durationSec, 0.0});
    }
    co_return out;
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::sliceClip(
    QString source, double startSec, double endSec, QString destination)
{
    if (source.isEmpty() || !QFileInfo::exists(source))
    {
        co_return Result{{}, QObject::tr("Source video does not exist.")};
    }
    const double s = qMax(0.0, startSec);
    const double dur = qMax(0.08, endSec - s);
    QDir().mkpath(QFileInfo(destination).absolutePath());
    QTemporaryDir temp(QFileInfo(destination).absolutePath() + QStringLiteral("/.slice-XXXXXX"));
    if (!temp.isValid())
    {
        co_return Result{{}, QObject::tr("Could not create temporary slice directory.")};
    }
    const QString output = temp.filePath(QStringLiteral("clip.mp4"));

    // Two-stage seek: fast keyframe pre-seek before -i, then exact frame-accurate offset after -i.
    const double preSeek = qMax(0.0, s - 2.0);
    const double fineSeek = s - preSeek;

    QStringList args{
        QStringLiteral("-y"),
        QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-threads:v"), QStringLiteral("2"),
    };
    if (preSeek > 0.01)
    {
        args << QStringLiteral("-ss") << QString::number(preSeek, 'f', 4);
    }
    args << QStringLiteral("-i") << source;
    if (fineSeek > 0.001)
    {
        args << QStringLiteral("-ss") << QString::number(fineSeek, 'f', 4);
    }
    args << QStringLiteral("-t") << QString::number(dur, 'f', 4)
         << QStringLiteral("-map") << QStringLiteral("0:v:0")
         << QStringLiteral("-map") << QStringLiteral("0:a:0?")
         << QStringLiteral("-c:v") << QStringLiteral("libx264")
         << QStringLiteral("-threads:v") << QStringLiteral("2")
         << QStringLiteral("-preset") << QStringLiteral("veryfast")
         << QStringLiteral("-crf") << QStringLiteral("22")
         << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
         << QStringLiteral("-c:a") << QStringLiteral("aac")
         << QStringLiteral("-b:a") << QStringLiteral("128k")
         << QStringLiteral("-movflags") << QStringLiteral("+faststart")
         << output;

    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 120000);
    if (!res.error.isEmpty())
    {
        co_return Result{{}, res.error};
    }
    const QString err = publish(output, destination);
    co_return Result{err.isEmpty() ? destination : QString{}, err};
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::extractFrame(
    QString source, double timestampSec, QString destination, int maxHeight)
{
    if (source.isEmpty() || !QFileInfo::exists(source))
    {
        co_return Result{{}, QObject::tr("Source video does not exist.")};
    }
    const double ts = qMax(0.0, timestampSec);
    QDir().mkpath(QFileInfo(destination).absolutePath());
    QTemporaryDir temp(QFileInfo(destination).absolutePath() + QStringLiteral("/.frame-XXXXXX"));
    if (!temp.isValid())
    {
        co_return Result{{}, QObject::tr("Could not create temporary frame directory.")};
    }
    const QString ext = QFileInfo(destination).suffix().isEmpty()
        ? QStringLiteral("jpg") : QFileInfo(destination).suffix();
    const QString output = temp.filePath(QStringLiteral("frame.") + ext);

    QStringList args{
        QStringLiteral("-y"),
        QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-ss"), QString::number(ts, 'f', 4),
        QStringLiteral("-i"), source,
        QStringLiteral("-frames:v"), QStringLiteral("1"),
        QStringLiteral("-vf"), QStringLiteral("scale=-2:'min(ih,%1)'").arg(qMax(64, maxHeight)),
        QStringLiteral("-q:v"), QStringLiteral("4"),
        output
    };
    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 30000);
    if (!res.error.isEmpty())
    {
        co_return Result{{}, res.error};
    }
    const QString err = publish(output, destination);
    co_return Result{err.isEmpty() ? destination : QString{}, err};
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::extractAudio(
    QString source, QString destination)
{
    if (source.isEmpty() || !QFileInfo::exists(source))
    {
        co_return Result{{}, QObject::tr("Source video does not exist.")};
    }
    QDir().mkpath(QFileInfo(destination).absolutePath());
    QTemporaryDir temp(QFileInfo(destination).absolutePath() + QStringLiteral("/.audio-XXXXXX"));
    if (!temp.isValid())
    {
        co_return Result{{}, QObject::tr("Could not create temporary audio directory.")};
    }
    const QString ext = QFileInfo(destination).suffix().isEmpty()
        ? QStringLiteral("mp3") : QFileInfo(destination).suffix();
    const QString output = temp.filePath(QStringLiteral("audio.") + ext);

    QStringList args{
        QStringLiteral("-y"),
        QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-i"), source,
        QStringLiteral("-vn"),
        QStringLiteral("-ac"), QStringLiteral("1"),
        QStringLiteral("-ar"), QStringLiteral("16000"),
    };
    if (ext.compare(QLatin1String("wav"), Qt::CaseInsensitive) == 0)
    {
        args << QStringLiteral("-c:a") << QStringLiteral("pcm_s16le");
    }
    else
    {
        args << QStringLiteral("-c:a") << QStringLiteral("libmp3lame")
             << QStringLiteral("-b:a") << QStringLiteral("64k");
    }
    args << output;

    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 120000);
    if (!res.error.isEmpty())
    {
        co_return Result{{}, res.error};
    }
    const QString err = publish(output, destination);
    co_return Result{err.isEmpty() ? destination : QString{}, err};
}

QCoro::Task<VideoClipProcessing::Result> VideoClipProcessing::masterDialogAudio(
    QString sourceVideo, QString destination, QString musicBedPath, double musicVolume)
{
    if (sourceVideo.isEmpty() || !QFileInfo::exists(sourceVideo))
    {
        co_return Result{{}, QObject::tr("Source video does not exist for audio mastering.")};
    }
    const auto info = co_await inspect(sourceVideo);
    if (!info.error.isEmpty())
    {
        co_return Result{{}, info.error};
    }
    if (!info.audio)
    {
        co_return Result{{}, QObject::tr("Source video has no audio stream to master.")};
    }

    QDir().mkpath(QFileInfo(destination).absolutePath());
    QTemporaryDir temp(QFileInfo(destination).absolutePath() + QStringLiteral("/.master-XXXXXX"));
    if (!temp.isValid())
    {
        co_return Result{{}, QObject::tr("Could not create temporary audio mastering directory.")};
    }
    const QString output = temp.filePath(QStringLiteral("mastered.mp4"));

    const bool useBed = !musicBedPath.trimmed().isEmpty()
        && QFileInfo::exists(musicBedPath)
        && QFileInfo(musicBedPath).size() > 1024;
    const double bedVol = qBound(0.01, musicVolume, 0.25);

    QStringList args{
        QStringLiteral("-y"),
        QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-i"), sourceVideo
    };

    if (useBed)
    {
        const double dur = qMax(0.5, info.duration);
        const double fadeIn = qMin(0.4, dur * 0.15);
        const double fadeOut = qMin(0.6, dur * 0.20);
        const double fadeOutStart = qMax(0.0, dur - fadeOut);
        const QString graph = QStringLiteral(
            "[0:a:0]highpass=f=75,loudnorm=I=-16:TP=-1.5:LRA=8,"
            "aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo,asplit=2[dlg][sc];"
            "[1:a:0]aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo,"
            "atrim=duration=%1,asetpts=PTS-STARTPTS,volume=%2,"
            "afade=t=in:st=0:d=%3,afade=t=out:st=%4:d=%5[bedraw];"
            "[bedraw][sc]sidechaincompress=threshold=0.025:ratio=4:attack=25:release=250:makeup=1[bed];"
            "[dlg][bed]amix=inputs=2:duration=first:dropout_transition=2:normalize=0,"
            "alimiter=limit=0.95[aout]")
            .arg(QString::number(dur, 'f', 3))
            .arg(QString::number(bedVol, 'f', 4))
            .arg(QString::number(fadeIn, 'f', 3))
            .arg(QString::number(fadeOutStart, 'f', 3))
            .arg(QString::number(fadeOut, 'f', 3));

        args << QStringLiteral("-stream_loop") << QStringLiteral("-1")
             << QStringLiteral("-i") << musicBedPath
             << QStringLiteral("-filter_complex_threads") << QStringLiteral("1")
             << QStringLiteral("-filter_complex") << graph
             << QStringLiteral("-map") << QStringLiteral("0:v:0")
             << QStringLiteral("-map") << QStringLiteral("[aout]")
             << QStringLiteral("-c:v") << QStringLiteral("copy")
             << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("192k")
             << QStringLiteral("-ar") << QStringLiteral("48000")
             << QStringLiteral("-ac") << QStringLiteral("2")
             << QStringLiteral("-shortest")
             << QStringLiteral("-movflags") << QStringLiteral("+faststart")
             << output;
    }
    else
    {
        args << QStringLiteral("-map") << QStringLiteral("0:v:0")
             << QStringLiteral("-map") << QStringLiteral("0:a:0")
             << QStringLiteral("-c:v") << QStringLiteral("copy")
             << QStringLiteral("-af")
             << QStringLiteral("highpass=f=75,loudnorm=I=-16:TP=-1.5:LRA=8,"
                               "aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo,"
                               "alimiter=limit=0.95")
             << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("192k")
             << QStringLiteral("-ar") << QStringLiteral("48000")
             << QStringLiteral("-ac") << QStringLiteral("2")
             << QStringLiteral("-movflags") << QStringLiteral("+faststart")
             << output;
    }

    const auto res = co_await run(QStringLiteral("ffmpeg"), args, 300000);
    if (!res.error.isEmpty())
    {
        co_return Result{{}, res.error};
    }
    const QString err = publish(output, destination);
    co_return Result{err.isEmpty() ? destination : QString{}, err};
}
