// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "ImageGeneratorGeminiWeb.h"

#include "../videogen/AbstractVideoGenerator.h"

#include <chrono>

#include <QCoro/QCoroTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

#ifndef IMAGE_GEN_SCRIPT_DIR
#define IMAGE_GEN_SCRIPT_DIR ""
#endif

const QString ImageGeneratorGeminiWeb::GENERATOR_ID = QStringLiteral("gemini-web-ultra");

ImageGeneratorGeminiWeb::ImageGeneratorGeminiWeb() = default;

ImageGeneratorGeminiWeb::~ImageGeneratorGeminiWeb()
{
    _stopWorkerInternal();
}

QString ImageGeneratorGeminiWeb::getId() const
{
    return GENERATOR_ID;
}

QString ImageGeneratorGeminiWeb::getName() const
{
    return QStringLiteral("Gemini Web Ultra (browser)");
}

QList<AbstractImageGenerator::SettingSpec> ImageGeneratorGeminiWeb::availableSettings() const
{
    return {
        {QStringLiteral("accountEmail"),
         QObject::tr("Google account email to verify on Gemini Web (default cbettingerpro@gmail.com)"),
         QStringLiteral("cbettingerpro@gmail.com")},
        {QStringLiteral("requireUltra"),
         QObject::tr("Verify Google AI Ultra badge on the selected Gemini account before generating"),
         true},
        {QStringLiteral("deleteChatOnFinish"),
         QObject::tr("Delete the temporary Gemini chat after downloading generated image(s)"),
         true},
        {QStringLiteral("useSystemChromeProfile"),
         QObject::tr("Reuse system Chrome profile when Chrome is closed (otherwise shared QuantumSocial profile)"),
         true},
        {QStringLiteral("generationTimeoutSec"),
         QObject::tr("Maximum seconds to wait for each Gemini Web image generation"),
         180},
    };
}

bool ImageGeneratorGeminiWeb::isWorkerRunning() const
{
    return m_worker && m_worker->state() != QProcess::NotRunning;
}

void ImageGeneratorGeminiWeb::stopWorker()
{
    _stopWorkerInternal();
}

void ImageGeneratorGeminiWeb::_stopWorkerInternal() const
{
    if (!m_worker)
    {
        return;
    }
    if (m_worker->state() != QProcess::NotRunning)
    {
        m_worker->closeWriteChannel();
        if (!m_worker->waitForFinished(5000))
        {
            m_worker->kill();
            m_worker->waitForFinished(2000);
        }
    }
    m_worker.reset();
}

QCoro::Task<AbstractImageGenerator::Result> ImageGeneratorGeminiWeb::generate(
    const QString &prompt,
    const QStringList &referenceImagePaths,
    int imageCount,
    const QString &outputDir,
    const QVariantMap &settings,
    AbstractCli *cli,
    const std::function<void(const QString &)> &logProgress,
    const std::function<void(const QString &)> &recordLesson) const
{
    Q_UNUSED(cli);
    Q_UNUSED(recordLesson);

    Result result;
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (python.isEmpty())
    {
        result.errorMessage = QObject::tr("python3 was not found on PATH.");
        co_return result;
    }

    const QString scriptPath = QDir(QString::fromUtf8(IMAGE_GEN_SCRIPT_DIR))
        .filePath(QStringLiteral("generate_image_gemini.py"));
    if (!QFileInfo::exists(scriptPath))
    {
        result.errorMessage = QObject::tr("Gemini Web image script not found at %1.").arg(scriptPath);
        co_return result;
    }

    QDir outDir(outputDir);
    outDir.mkpath(QStringLiteral("."));

    const QString promptPath = outDir.absoluteFilePath(QStringLiteral("gemini_web_image_prompt.txt"));
    QFile promptFile(promptPath);
    if (!promptFile.open(QFile::WriteOnly | QFile::Truncate))
    {
        result.errorMessage = QObject::tr("Could not write prompt file %1.").arg(promptPath);
        co_return result;
    }
    promptFile.write(prompt.toUtf8());
    promptFile.close();

    // Release any browser-backed video workers that share ~/.cache/quantumsocial/gemini-profile
    // so Chrome never collides on its profile lock.
    AbstractVideoGenerator::stopAllWorkers();

    if (!m_worker || m_worker->state() == QProcess::NotRunning)
    {
        if (logProgress)
        {
            logProgress(QObject::tr("Starting Gemini Web Ultra browser image worker (account: %1)…")
                            .arg(settings.value(QStringLiteral("accountEmail"),
                                                QStringLiteral("cbettingerpro@gmail.com")).toString()));
        }
        m_worker = std::make_unique<QProcess>();
        m_worker->setProcessChannelMode(QProcess::SeparateChannels);
        const QStringList workerArgs{scriptPath, QStringLiteral("--worker")};
        m_worker->start(python, workerArgs);
        if (!m_worker->waitForStarted(5000))
        {
            result.errorMessage = QObject::tr("Could not start Gemini Web image worker (%1).")
                .arg(m_worker->errorString());
            m_worker.reset();
            co_return result;
        }
    }

    QVariantMap effSettings = settings;
    if (!effSettings.contains(QStringLiteral("accountEmail")))
    {
        effSettings.insert(QStringLiteral("accountEmail"), QStringLiteral("cbettingerpro@gmail.com"));
    }
    if (!effSettings.contains(QStringLiteral("requireUltra")))
    {
        effSettings.insert(QStringLiteral("requireUltra"), true);
    }

    QStringList fileNames;
    if (effSettings.contains(QStringLiteral("fileNames")))
    {
        fileNames = effSettings.take(QStringLiteral("fileNames")).toStringList();
    }
    else if (effSettings.contains(QStringLiteral("outputFileName")))
    {
        const QString single = effSettings.take(QStringLiteral("outputFileName")).toString().trimmed();
        if (!single.isEmpty())
        {
            fileNames << single;
        }
    }

    QJsonObject request;
    request.insert(QStringLiteral("promptFile"), promptPath);
    request.insert(QStringLiteral("outputDir"), outDir.absolutePath());
    request.insert(QStringLiteral("imageCount"), qMax(1, imageCount));
    if (!fileNames.isEmpty())
    {
        request.insert(QStringLiteral("fileNames"), QJsonArray::fromStringList(fileNames));
    }
    request.insert(QStringLiteral("referenceImages"), QJsonArray::fromStringList(referenceImagePaths));
    request.insert(QStringLiteral("settings"), QJsonObject::fromVariantMap(effSettings));

    m_worker->write(QJsonDocument{request}.toJson(QJsonDocument::Compact) + "\n");

    const int perImgSec = qMax(60, effSettings.value(QStringLiteral("generationTimeoutSec"), 180).toInt());
    const qint64 timeoutMs = static_cast<qint64>(perImgSec * qMax(1, imageCount) + 360) * 1000;
    QElapsedTimer timer;
    timer.start();
    QJsonDocument doc;
    while (timer.elapsed() < timeoutMs)
    {
        if (m_worker->canReadLine())
        {
            const QByteArray line = m_worker->readLine().trimmed();
            if (line.isEmpty())
            {
                continue;
            }
            QJsonParseError err;
            doc = QJsonDocument::fromJson(line, &err);
            if (err.error == QJsonParseError::NoError && doc.isObject())
            {
                break;
            }
            doc = QJsonDocument{};
            continue;
        }
        if (m_worker->state() == QProcess::NotRunning)
        {
            break;
        }
        co_await QCoro::sleepFor(std::chrono::milliseconds(100));
    }

    if (doc.isNull() || !doc.isObject())
    {
        const QByteArray stderrOut = m_worker->readAllStandardError().trimmed();
        result.errorMessage = m_worker->state() == QProcess::NotRunning
            ? QObject::tr("Gemini Web image worker stopped unexpectedly: %1")
                  .arg(QString::fromUtf8(stderrOut).left(300))
            : QObject::tr("Gemini Web image worker timed out.");
        m_worker->kill();
        m_worker->waitForFinished(2000);
        m_worker.reset();
        co_return result;
    }

    const QJsonObject obj = doc.object();
    for (const QJsonValue &v : obj.value(QStringLiteral("images")).toArray())
    {
        const QString p = v.toString().trimmed();
        if (!p.isEmpty() && QFileInfo::exists(p))
        {
            result.imagePaths << p;
        }
    }
    result.errorMessage = obj.value(QStringLiteral("error")).toString().trimmed();
    result.rejected = obj.value(QStringLiteral("rejected")).toBool(false);
    result.quotaExceeded = obj.value(QStringLiteral("quotaExceeded")).toBool(false);
    result.quotaResetAtIso = obj.value(QStringLiteral("quotaResetAt")).toString().trimmed();
    result.retryAfterSec = obj.value(QStringLiteral("retryAfterSec")).toInt(-1);

    co_return result;
}

DECLARE_IMAGE_GENERATOR(ImageGeneratorGeminiWeb)
