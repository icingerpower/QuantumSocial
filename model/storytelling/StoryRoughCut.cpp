#include "StoryRoughCut.h"
#include "StoryDevelopment.h"

#include <QCoro/QCoroTimer>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>

namespace Storytelling
{
static QCoro::Task<bool> render(const QString &dir, QStringList args, const bool &cancelled)
{
    QProcess proc;
    proc.setWorkingDirectory(dir);
    proc.start("ffmpeg", QStringList{"-nostdin", "-y", "-v", "error"} + args);
    QElapsedTimer timer;
    timer.start();
    while (proc.state() != QProcess::NotRunning)
    {
        if (cancelled || timer.elapsed() > 90000)
        {
            proc.kill();
            proc.waitForFinished(2000);
            co_return false;
        }
        co_await QCoro::sleepFor(std::chrono::milliseconds(40));
    }
    co_return proc.error() != QProcess::FailedToStart && proc.exitStatus() == QProcess::NormalExit
        && proc.exitCode() == 0;
}

QCoro::Task<QString> renderRoughCut(QDir folder, int part, QJsonArray &rows, QString language,
                                   const bool &cancelled)
{
    QTemporaryDir tmp(folder.filePath(".rough-XXXXXX"));
    if (!tmp.isValid() || rows.isEmpty()) co_return QString{};
    const auto name = QStringLiteral("rough_part_%1").arg(part);
    QStringList args, filters, pairs;
    const bool english = language.isEmpty() || language.startsWith("en", Qt::CaseInsensitive);
    double cursor = 0;
    for (int i = 0; i < rows.size(); ++i)
    {
        if (cancelled) co_return QString{};
        auto row = rows.at(i).toObject();
        const auto d = row.value("blocking").toObject();
        const auto line = row.value("line").toString();
        const auto seconds = row.value("seconds").toDouble();
        const auto dur = QString::number(seconds, 'f', 3);
        row.insert("startSec", cursor);
        cursor += seconds;
        // Never put authored text or paths into a filter graph.
        const auto base = QString::number(i);
        const auto audio = base + ".pcm";
        double reading = 0;
        if (english && !line.isEmpty())
        {
            QFile text(tmp.filePath(base + ".txt"));
            if (!text.open(QIODevice::WriteOnly)) co_return QString{};
            text.write(line.toUtf8());
            text.close();
            const QStringList synth{"-f", "lavfi", "-i", "flite=textfile=" + base + ".txt:voice=slt",
                                    "-ar", "16000", "-ac", "1", "-f", "s16le", audio};
            if (co_await render(tmp.path(), synth, cancelled))
                reading = QFileInfo(tmp.filePath(audio)).size() / 32000.;
        }
        args << "-threads" << "1" << "-i" << folder.absoluteFilePath(row.value("frame").toString());
        filters << QString("[%1:v]scale=270:480:force_original_aspect_ratio=decrease,pad=270:480:(ow-iw)/2:(oh-ih)/2,"
                           "setsar=1,format=yuv420p,tpad=stop_mode=clone:stop_duration=%2,fps=10,trim=duration=%2,setpts=PTS-STARTPTS[v%3]")
                       .arg(i * 2).arg(dur, base);
        const double hold = d.value("holdSec").toDouble();
        const double delay = d.value("timing") == "before" ? hold : 0.;
        const double available = qMax(0.5, seconds - (d.value("timing") == "under" ? 0. : hold));
        const double speed = qMax(1., reading / available);
        if (reading > 0)
            args << "-f" << "s16le" << "-ar" << "16000" << "-ac" << "1" << "-i" << audio;
        else
            args << "-f" << "lavfi" << "-i" << "anullsrc=r=16000:cl=mono";
        filters << QString("[%1:a]aformat=sample_fmts=s16:channel_layouts=mono,atempo=%2,adelay=%3,apad,atrim=duration=%4,asetpts=PTS-STARTPTS[a%5]")
                       .arg(i * 2 + 1).arg(speed, 0, 'f', 4).arg(qRound(delay * 1000)).arg(dur, base);
        pairs << QString("[v%1][a%1]").arg(i);
        row.insert("scratchSpeechSec", reading);
        row.insert("scratchSpeed", speed);
        rows.replace(i, row);
    }
    filters << pairs.join("") + QString("concat=n=%1:v=1:a=1[v][a]").arg(rows.size());
    const auto output = name + ".mp4";
    args << "-filter_complex_threads" << "2" << "-filter_complex" << filters.join(';')
         << "-map" << "[v]" << "-map" << "[a]" << "-c:v" << "libx264" << "-preset" << "ultrafast"
         << "-threads" << "2" << "-c:a" << "aac" << output;
    if (!(co_await render(tmp.path(), args, cancelled))) co_return QString{};
    QFile::remove(folder.filePath(output));
    if (!QFile::rename(tmp.filePath(output), folder.filePath(output))) co_return QString{};
    if (!Development::writeObject(folder.filePath(name + ".json"), {{"shots", rows}, {"duration", cursor}}))
        co_return QString{};
    co_return output;
}
}
