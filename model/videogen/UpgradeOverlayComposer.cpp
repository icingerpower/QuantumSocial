// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "UpgradeOverlayComposer.h"

#include "model/research/ResearchStore.h"

#include <QColor>
#include <QCoro/QCoroTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <chrono>
#include <cmath>
#include <cstdint>

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

struct CmdResult
{
    QByteArray stdOut;
    QByteArray stdErr;
    QString error;
};

QCoro::Task<CmdResult> runCommandAsync(QString program, QStringList args, int timeoutMs)
{
    const QString exe = QStandardPaths::findExecutable(program);
    if (exe.isEmpty())
    {
        co_return CmdResult{{}, {}, QObject::tr("%1 was not found on PATH.").arg(program)};
    }
    QProcess proc;
    proc.start(exe, args);
    if (!proc.waitForStarted(5000))
    {
        co_return CmdResult{{}, {}, proc.errorString()};
    }
    QElapsedTimer timer;
    timer.start();
    while (proc.state() != QProcess::NotRunning && timer.elapsed() < timeoutMs)
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(100));
    }
    if (proc.state() != QProcess::NotRunning)
    {
        proc.kill();
        proc.waitForFinished(2000);
        co_return CmdResult{{}, {}, QObject::tr("%1 timed out.").arg(program)};
    }
    const QByteArray out = proc.readAllStandardOutput();
    const QByteArray err = proc.readAllStandardError();
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
    {
        co_return CmdResult{out, err, QObject::tr("%1 failed: %2")
            .arg(program, QString::fromUtf8(err.right(800)))};
    }
    co_return CmdResult{out, err, {}};
}

struct VideoProbe
{
    int width = 720;
    int height = 1280;
    double duration = 0.0;
    bool hasAudio = false;
    QString error;
};

QCoro::Task<VideoProbe> probeVideo(QString path)
{
    VideoProbe info;
    const QStringList args{
        QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-show_streams"), QStringLiteral("-show_format"),
        QStringLiteral("-of"), QStringLiteral("json"), path};
    const auto res = co_await runCommandAsync(QStringLiteral("ffprobe"), args, 20000);
    if (!res.error.isEmpty())
    {
        info.error = res.error;
        co_return info;
    }
    const QJsonObject root = QJsonDocument::fromJson(res.stdOut).object();
    for (const QJsonValue &sv : root.value(QStringLiteral("streams")).toArray())
    {
        const QJsonObject st = sv.toObject();
        const QString kind = st.value(QStringLiteral("codec_type")).toString();
        if (kind == QLatin1String("video") && info.duration <= 0.0)
        {
            const int w = st.value(QStringLiteral("width")).toInt();
            const int h = st.value(QStringLiteral("height")).toInt();
            if (w > 0 && h > 0)
            {
                info.width = w;
                info.height = h;
            }
            info.duration = st.value(QStringLiteral("duration")).toString().toDouble();
        }
        if (kind == QLatin1String("audio"))
        {
            info.hasAudio = true;
        }
    }
    if (info.duration <= 0.0)
    {
        info.duration = root.value(QStringLiteral("format")).toObject()
            .value(QStringLiteral("duration")).toString().toDouble();
    }
    if (!std::isfinite(info.duration) || info.duration <= 0.0)
    {
        info.error = QObject::tr("Could not probe duration of %1.").arg(path);
    }
    co_return info;
}

QString copyAtomic(const QString &src, const QString &dst)
{
    QFile in(src);
    QSaveFile out(dst);
    if (!in.open(QIODevice::ReadOnly)) return in.errorString();
    if (!out.open(QIODevice::WriteOnly)) return out.errorString();
    while (!in.atEnd())
    {
        const QByteArray chunk = in.read(1024 * 1024);
        if (chunk.isEmpty() && in.error() != QFile::NoError) return in.errorString();
        if (out.write(chunk) != chunk.size()) return out.errorString();
    }
    if (!out.commit()) return out.errorString();
    return {};
}

QColor rarityAccentColor(const QString &classification, const QString &visualStyle)
{
    const QString low = classification.trimmed().toLower();
    if (low == QLatin1String("legendary")) return QColor(245, 198, 86);  // Champagne Gold
    if (low == QLatin1String("epic")) return QColor(192, 132, 252);      // Amethyst Lilac
    if (low == QLatin1String("rare")) return QColor(96, 165, 250);       // Sapphire Mist
    if (low == QLatin1String("classic")) return QColor(212, 212, 216);   // Platinum Silver
    if (visualStyle == QLatin1String("luxury_upgrade")) return QColor(218, 185, 118);
    if (visualStyle == QLatin1String("gaming_rpg")) return QColor(168, 85, 247);
    return QColor(196, 152, 244); // luxury_gaming default
}

void writeLe16(QByteArray &buf, uint16_t v)
{
    buf.append(static_cast<char>(v & 0xFF));
    buf.append(static_cast<char>((v >> 8) & 0xFF));
}

void writeLe32(QByteArray &buf, uint32_t v)
{
    buf.append(static_cast<char>(v & 0xFF));
    buf.append(static_cast<char>((v >> 8) & 0xFF));
    buf.append(static_cast<char>((v >> 16) & 0xFF));
    buf.append(static_cast<char>((v >> 24) & 0xFF));
}

bool writePcmWav(const QString &path, const QList<double> &leftSamples, const QList<double> &rightSamples,
                 int sampleRate, QString *outError)
{
    const int n = qMin(leftSamples.size(), rightSamples.size());
    const uint32_t dataBytes = static_cast<uint32_t>(n * 2 * 2); // stereo 16-bit
    QByteArray wav;
    wav.reserve(44 + int(dataBytes));
    wav.append("RIFF", 4);
    writeLe32(wav, 36 + dataBytes);
    wav.append("WAVE", 4);
    wav.append("fmt ", 4);
    writeLe32(wav, 16);
    writeLe16(wav, 1); // PCM
    writeLe16(wav, 2); // stereo
    writeLe32(wav, static_cast<uint32_t>(sampleRate));
    writeLe32(wav, static_cast<uint32_t>(sampleRate * 4));
    writeLe16(wav, 4);
    writeLe16(wav, 16);
    wav.append("data", 4);
    writeLe32(wav, dataBytes);

    for (int i = 0; i < n; ++i)
    {
        const double l = qBound(-1.0, leftSamples[i], 1.0);
        const double r = qBound(-1.0, rightSamples[i], 1.0);
        const int16_t li = static_cast<int16_t>(std::lround(l * 30000.0));
        const int16_t ri = static_cast<int16_t>(std::lround(r * 30000.0));
        writeLe16(wav, static_cast<uint16_t>(li));
        writeLe16(wav, static_cast<uint16_t>(ri));
    }

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(wav) != wav.size() || !f.commit())
    {
        if (outError) *outError = f.errorString();
        return false;
    }
    return true;
}

} // namespace

QJsonObject UpgradeOverlayComposer::UpgradeOverlaySpec::toJson() const
{
    QJsonArray statsArr;
    for (const auto &st : stats)
    {
        statsArr.append(QJsonObject{
            {QStringLiteral("name"), st.first},
            {QStringLiteral("value"), st.second}
        });
    }
    return QJsonObject{
        {QStringLiteral("enabled"), enabled},
        {QStringLiteral("visualStyle"), visualStyle},
        {QStringLiteral("eyebrow"), eyebrow},
        {QStringLiteral("brandName"), brandName},
        {QStringLiteral("websiteDomain"), websiteDomain},
        {QStringLiteral("productName"), productName},
        {QStringLiteral("productType"), productType},
        {QStringLiteral("showPrice"), showPrice},
        {QStringLiteral("priceText"), priceText},
        {QStringLiteral("classification"), classification},
        {QStringLiteral("stats"), statsArr},
        {QStringLiteral("statusLabel"), statusLabel},
        {QStringLiteral("thumbnailPath"), thumbnailPath},
        {QStringLiteral("triggerTimeSec"), triggerTimeSec},
        {QStringLiteral("durationSec"), durationSec},
        {QStringLiteral("soundEffectId"), soundEffectId},
        {QStringLiteral("sfxVolume"), sfxVolume}
    };
}

UpgradeOverlayComposer::UpgradeOverlaySpec UpgradeOverlayComposer::UpgradeOverlaySpec::fromJson(
    const QJsonObject &obj)
{
    UpgradeOverlaySpec s;
    s.enabled = obj.value(QStringLiteral("enabled")).toBool(false);
    s.visualStyle = obj.value(QStringLiteral("visualStyle")).toString(QStringLiteral("luxury_gaming")).trimmed();
    if (s.visualStyle.isEmpty()) s.visualStyle = QStringLiteral("luxury_gaming");
    s.eyebrow = obj.value(QStringLiteral("eyebrow")).toString(QStringLiteral("STYLE UPGRADE / ITEM UNLOCKED"));
    s.brandName = obj.value(QStringLiteral("brandName")).toString(QStringLiteral("PRADIZE"));
    s.websiteDomain = obj.value(QStringLiteral("websiteDomain")).toString().trimmed();
    s.productName = obj.value(QStringLiteral("productName")).toString().trimmed();
    s.productType = obj.value(QStringLiteral("productType")).toString().trimmed();
    s.showPrice = obj.value(QStringLiteral("showPrice")).toBool(false);
    s.priceText = obj.value(QStringLiteral("priceText")).toString().trimmed();
    s.classification = obj.value(QStringLiteral("classification")).toString().trimmed();
    for (const QJsonValue &v : obj.value(QStringLiteral("stats")).toArray())
    {
        const QJsonObject so = v.toObject();
        const QString name = so.value(QStringLiteral("name")).toString().trimmed();
        const int val = so.value(QStringLiteral("value")).toInt(0);
        if (!name.isEmpty() && val != 0)
        {
            s.stats.append({name, val});
        }
    }
    s.statusLabel = obj.value(QStringLiteral("statusLabel")).toString(QStringLiteral("EQUIPPED"));
    s.thumbnailPath = obj.value(QStringLiteral("thumbnailPath")).toString().trimmed();
    s.triggerTimeSec = qMax(0.0, obj.value(QStringLiteral("triggerTimeSec")).toDouble(0.0));
    s.durationSec = qBound(0.6, obj.value(QStringLiteral("durationSec")).toDouble(3.6), 8.0);
    s.soundEffectId = obj.value(QStringLiteral("soundEffectId")).toString(QStringLiteral("pradize_unlock_01")).trimmed();
    s.sfxVolume = qBound(0.0, obj.value(QStringLiteral("sfxVolume")).toDouble(0.85), 1.5);
    return s;
}

QList<QPair<QString, int>> UpgradeOverlayComposer::UpgradeOverlaySpec::defaultStatsForProduct(
    const QJsonObject &product)
{
    const QJsonObject customStats = product.value(QStringLiteral("upgradeStats")).toObject();
    if (!customStats.isEmpty())
    {
        QList<QPair<QString, int>> out;
        for (auto it = customStats.begin(); it != customStats.end(); ++it)
        {
            if (!it.key().trimmed().isEmpty() && it.value().toInt(0) != 0)
            {
                out.append({it.key().trimmed(), it.value().toInt()});
            }
        }
        if (!out.isEmpty())
        {
            return out;
        }
    }
    const QString text = (product.value(QStringLiteral("title")).toString()
                          + QLatin1Char(' ') + product.value(QStringLiteral("color")).toString()
                          + QLatin1Char(' ') + product.value(QStringLiteral("category")).toString()).toLower();
    if (text.contains(QLatin1String("thigh")) || text.contains(QLatin1String("over-the-knee"))
        || text.contains(QLatin1String("boot")))
    {
        return {{QStringLiteral("Audacity"), 45}, {QStringLiteral("Confidence"), 40}};
    }
    if (text.contains(QLatin1String("platform")) || text.contains(QLatin1String("chunky")))
    {
        return {{QStringLiteral("Boldness"), 50}, {QStringLiteral("Distinction"), 35}};
    }
    if (text.contains(QLatin1String("rainbow")) || text.contains(QLatin1String("holographic"))
        || text.contains(QLatin1String("iridescent")) || text.contains(QLatin1String("leopard"))
        || text.contains(QLatin1String("cheetah")) || text.contains(QLatin1String("glitter")))
    {
        return {{QStringLiteral("Originality"), 50}, {QStringLiteral("Boldness"), 40}};
    }
    return {{QStringLiteral("Elegance"), 35}, {QStringLiteral("Boldness"), 50}};
}

QString UpgradeOverlayComposer::UpgradeOverlaySpec::defaultClassificationForProduct(
    const QJsonObject &product)
{
    const QString custom = product.value(QStringLiteral("upgradeClassification")).toString().trimmed();
    if (!custom.isEmpty())
    {
        return custom;
    }
    const QString text = (product.value(QStringLiteral("title")).toString()
                          + QLatin1Char(' ') + product.value(QStringLiteral("color")).toString()).toLower();
    if (text.contains(QLatin1String("holographic")) || text.contains(QLatin1String("rainbow"))
        || text.contains(QLatin1String("crystal")) || text.contains(QLatin1String("thigh")))
    {
        return QStringLiteral("Legendary");
    }
    if (text.contains(QLatin1String("platform")) || text.contains(QLatin1String("leopard"))
        || text.contains(QLatin1String("cheetah")) || text.contains(QLatin1String("glitter")))
    {
        return QStringLiteral("Epic");
    }
    return QStringLiteral("Rare");
}

UpgradeOverlayComposer::UpgradeOverlaySpec UpgradeOverlayComposer::UpgradeOverlaySpec::fromProduct(
    const QJsonObject &product, const QString &visualStyle, bool showPrice)
{
    UpgradeOverlaySpec s;
    s.enabled = (visualStyle != QLatin1String("none") && !visualStyle.isEmpty());
    s.visualStyle = visualStyle.isEmpty() ? QStringLiteral("luxury_gaming") : visualStyle;
    const QString brand = product.value(QStringLiteral("brand")).toString().trimmed();
    s.brandName = brand.isEmpty() ? QStringLiteral("PRADIZE") : brand.toUpper();
    const QString customName = product.value(QStringLiteral("customName")).toString().trimmed();
    if (!customName.isEmpty())
    {
        s.productName = customName;
    }
    else
    {
        // Compact fallback from raw title (first 3 meaningful words)
        QString raw = product.value(QStringLiteral("title")).toString().trimmed();
        raw.remove(QStringLiteral("Pradize"), Qt::CaseInsensitive);
        const QStringList words = raw.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        s.productName = words.mid(0, qMin<int>(3, words.size())).join(QLatin1Char(' ')).trimmed();
    }
    s.productType = ResearchStore::productEffectiveType(product);
    s.showPrice = showPrice;
    s.priceText = ResearchStore::productFormattedPrice(product);
    s.classification = defaultClassificationForProduct(product);
    s.stats = defaultStatsForProduct(product);
    s.thumbnailPath = product.value(QStringLiteral("localImage")).toString().trimmed();
    if (s.visualStyle == QLatin1String("luxury_upgrade"))
    {
        s.eyebrow = QStringLiteral("STYLE UPGRADE");
        s.soundEffectId = QStringLiteral("luxury_chime_01");
    }
    else if (s.visualStyle == QLatin1String("gaming_rpg"))
    {
        s.eyebrow = QStringLiteral("ITEM UNLOCKED");
        s.soundEffectId = QStringLiteral("rpg_levelup_01");
    }
    else
    {
        s.eyebrow = QStringLiteral("STYLE UPGRADE / ITEM UNLOCKED");
        s.soundEffectId = QStringLiteral("pradize_unlock_01");
    }
    return s;
}

QJsonObject UpgradeOverlayComposer::TextCue::toJson() const
{
    return QJsonObject{
        {QStringLiteral("text"), text},
        {QStringLiteral("startSec"), startSec},
        {QStringLiteral("endSec"), endSec},
        {QStringLiteral("placement"), placement}
    };
}

UpgradeOverlayComposer::TextCue UpgradeOverlayComposer::TextCue::fromJson(const QJsonObject &obj)
{
    TextCue c;
    c.text = obj.value(QStringLiteral("text")).toString().trimmed();
    c.startSec = qMax(0.0, obj.value(QStringLiteral("startSec")).toDouble(0.0));
    c.endSec = qMax(c.startSec + 0.3, obj.value(QStringLiteral("endSec")).toDouble(c.startSec + 2.0));
    c.placement = obj.value(QStringLiteral("placement")).toString(QStringLiteral("subtitle")).trimmed();
    return c;
}

QImage UpgradeOverlayComposer::renderCardLayer(const UpgradeOverlaySpec &spec, int canvasWidth, int canvasHeight)
{
    const int w = qMax(240, canvasWidth);
    const int h = qMax(240, canvasHeight);
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    if (!spec.enabled || spec.visualStyle == QLatin1String("none"))
    {
        return img;
    }

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const bool isLuxury = (spec.visualStyle == QLatin1String("luxury_upgrade"));
    const bool isRpg = (spec.visualStyle == QLatin1String("gaming_rpg"));
    const QColor accent = rarityAccentColor(spec.classification, spec.visualStyle);

    // Safe-zone card geometry: sits cleanly in lower-middle above TikTok caption rail,
    // leaving right margin clear of TikTok's like/comment/share column.
    const int marginLeft = qRound(w * 0.065);
    const int marginRight = qRound(w * 0.135);
    const int cardW = qMax(200, w - marginLeft - marginRight);
    const int cardH = qRound(qBound(120.0, h * 0.165, 250.0));
    const int cardX = marginLeft;
    const int cardY = qRound(h * 0.625);
    const QRectF cardRect(cardX, cardY, cardW, cardH);
    const qreal radius = isRpg ? 10.0 : (isLuxury ? 14.0 : 18.0);

    // Subtle outer glow / drop shadow
    for (int g = 3; g >= 1; --g)
    {
        QColor shadowCol = isRpg ? QColor(accent.red(), accent.green(), accent.blue(), 22 * g)
                                 : QColor(0, 0, 0, 28 * g);
        p.setPen(Qt::NoPen);
        p.setBrush(shadowCol);
        p.drawRoundedRect(cardRect.adjusted(-g * 2.5, -g * 1.5, g * 2.5, g * 3.5), radius + g, radius + g);
    }

    // Card background gradient
    QLinearGradient bgGrad(cardRect.topLeft(), cardRect.bottomRight());
    if (isLuxury)
    {
        bgGrad.setColorAt(0.0, QColor(18, 15, 22, 234));
        bgGrad.setColorAt(1.0, QColor(32, 24, 34, 228));
    }
    else if (isRpg)
    {
        bgGrad.setColorAt(0.0, QColor(13, 18, 34, 240));
        bgGrad.setColorAt(1.0, QColor(28, 18, 48, 236));
    }
    else
    {
        // Hybrid luxury_gaming (PDF recommended default)
        bgGrad.setColorAt(0.0, QColor(28, 18, 38, 236));
        bgGrad.setColorAt(1.0, QColor(18, 14, 28, 234));
    }

    p.setBrush(bgGrad);
    p.setPen(QPen(QColor(accent.red(), accent.green(), accent.blue(), isLuxury ? 165 : 210),
                  isRpg ? 2.4 : 1.6));
    p.drawRoundedRect(cardRect, radius, radius);

    // Top hairline accent strip
    {
        QPainterPath clipPath;
        clipPath.addRoundedRect(cardRect, radius, radius);
        p.save();
        p.setClipPath(clipPath);
        QLinearGradient barGrad(cardRect.topLeft(), cardRect.topRight());
        barGrad.setColorAt(0.0, accent);
        barGrad.setColorAt(0.7, QColor(accent.red(), accent.green(), accent.blue(), 110));
        barGrad.setColorAt(1.0, Qt::transparent);
        p.setPen(Qt::NoPen);
        p.setBrush(barGrad);
        p.drawRect(QRectF(cardRect.left(), cardRect.top(), cardRect.width(), isRpg ? 4.5 : 3.0));
        p.restore();
    }

    // Corner HUD brackets for gaming_rpg
    if (isRpg)
    {
        p.setPen(QPen(accent, 2.8));
        const qreal bl = 14.0;
        const QRectF r = cardRect.adjusted(4, 4, -4, -4);
        p.drawLine(r.topLeft(), r.topLeft() + QPointF(bl, 0));
        p.drawLine(r.topLeft(), r.topLeft() + QPointF(0, bl));
        p.drawLine(r.topRight(), r.topRight() + QPointF(-bl, 0));
        p.drawLine(r.topRight(), r.topRight() + QPointF(0, bl));
        p.drawLine(r.bottomLeft(), r.bottomLeft() + QPointF(bl, 0));
        p.drawLine(r.bottomLeft(), r.bottomLeft() + QPointF(0, -bl));
        p.drawLine(r.bottomRight(), r.bottomRight() + QPointF(-bl, 0));
        p.drawLine(r.bottomRight(), r.bottomRight() + QPointF(0, -bl));
    }

    const qreal padX = qMax(14.0, cardW * 0.038);
    const qreal padY = qMax(12.0, cardH * 0.10);
    qreal contentLeft = cardRect.left() + padX;
    const qreal contentRight = cardRect.right() - padX;

    // Optional real catalog product thumbnail on the left
    if (!spec.thumbnailPath.isEmpty() && QFileInfo::exists(spec.thumbnailPath))
    {
        QImageReader reader(spec.thumbnailPath);
        reader.setAutoTransform(true);
        const QImage thumb = reader.read();
        if (!thumb.isNull())
        {
            const qreal boxSide = cardH - 2.0 * padY;
            const QRectF thumbRect(contentLeft, cardRect.top() + padY, boxSide, boxSide);
            p.save();
            QPainterPath tp;
            tp.addRoundedRect(thumbRect, 10.0, 10.0);
            p.setClipPath(tp);
            p.fillRect(thumbRect, QColor(20, 18, 28, 245));
            const QImage scaled = thumb.scaled(qRound(boxSide), qRound(boxSide),
                                               Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            const qreal tx = thumbRect.left() + (boxSide - scaled.width()) / 2.0;
            const qreal ty = thumbRect.top() + (boxSide - scaled.height()) / 2.0;
            p.drawImage(QPointF(tx, ty), scaled);
            p.restore();
            p.setPen(QPen(accent, 1.4));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(thumbRect, 10.0, 10.0);
            contentLeft = thumbRect.right() + padX * 0.85;
        }
    }

    const qreal textW = qMax(80.0, contentRight - contentLeft);
    qreal curY = cardRect.top() + padY;

    // Row 1: Eyebrow + optional Rarity pill
    QFont eyebrowFont = p.font();
    eyebrowFont.setPixelSize(qMax(11, qRound(cardH * 0.088)));
    eyebrowFont.setBold(true);
    eyebrowFont.setLetterSpacing(QFont::PercentageSpacing, 114.0);
    p.setFont(eyebrowFont);
    const QString eyebrowText = spec.eyebrow.trimmed().isEmpty()
        ? QStringLiteral("STYLE UPGRADE / ITEM UNLOCKED")
        : spec.eyebrow.trimmed().toUpper();
    p.setPen(QColor(accent.red(), accent.green(), accent.blue(), 235));

    qreal eyebrowMaxW = textW;
    if (!spec.classification.trimmed().isEmpty() && !isLuxury)
    {
        const QString badge = spec.classification.trimmed().toUpper();
        const QFontMetrics bfm(eyebrowFont);
        const qreal bw = bfm.horizontalAdvance(badge) + 16.0;
        const qreal bh = bfm.height() + 5.0;
        const QRectF bRect(contentRight - bw, curY - 1.0, bw, bh);
        p.save();
        p.setPen(QPen(accent, 1.1));
        p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 42));
        p.drawRoundedRect(bRect, bh / 2.0, bh / 2.0);
        p.setPen(accent.lighter(125));
        p.drawText(bRect, Qt::AlignCenter, badge);
        p.restore();
        eyebrowMaxW = qMax(48.0, textW - bw - 10.0);
    }
    QString fittedEyebrow = eyebrowText;
    int eyePx = eyebrowFont.pixelSize();
    while (eyePx > 9 && QFontMetrics(eyebrowFont).horizontalAdvance(fittedEyebrow) > eyebrowMaxW)
    {
        --eyePx;
        eyebrowFont.setPixelSize(eyePx);
    }
    p.setFont(eyebrowFont);
    const QFontMetrics efm(eyebrowFont);
    if (efm.horizontalAdvance(fittedEyebrow) > eyebrowMaxW && fittedEyebrow.contains(QLatin1String(" / ")))
    {
        fittedEyebrow = fittedEyebrow.section(QStringLiteral(" / "), 0, 0).trimmed();
    }
    fittedEyebrow = efm.elidedText(fittedEyebrow, Qt::ElideRight, qRound(eyebrowMaxW));
    p.drawText(QRectF(contentLeft, curY, eyebrowMaxW, eyebrowFont.pixelSize() + 6),
               Qt::AlignLeft | Qt::AlignVCenter, fittedEyebrow);
    curY += eyebrowFont.pixelSize() + cardH * 0.065;

    // Row 2: Exact Product Title ("PRADIZE SAVINA HEELS")
    QStringList titleParts;
    if (!spec.brandName.trimmed().isEmpty()) titleParts << spec.brandName.trimmed().toUpper();
    if (!spec.productName.trimmed().isEmpty())
    {
        const QString pUp = spec.productName.trimmed().toUpper();
        if (titleParts.isEmpty() || !pUp.startsWith(titleParts.first()))
        {
            titleParts << pUp;
        }
        else
        {
            titleParts = {pUp};
        }
    }
    if (!spec.productType.trimmed().isEmpty())
    {
        const QString tUp = spec.productType.trimmed().toUpper();
        if (!titleParts.join(QLatin1Char(' ')).contains(tUp))
        {
            titleParts << tUp;
        }
    }
    const QString fullTitle = titleParts.isEmpty() ? QStringLiteral("PRADIZE HEELS") : titleParts.join(QLatin1Char(' '));

    QFont titleFont(isLuxury ? QStringLiteral("Serif") : QStringLiteral("Sans"));
    int titlePx = qMax(16, qRound(cardH * 0.165));
    titleFont.setBold(true);
    titleFont.setPixelSize(titlePx);
    while (titlePx > 13 && QFontMetrics(titleFont).horizontalAdvance(fullTitle) > textW)
    {
        --titlePx;
        titleFont.setPixelSize(titlePx);
    }
    p.setFont(titleFont);
    p.setPen(QColor(255, 255, 255));
    const QString elidedTitle = QFontMetrics(titleFont).elidedText(fullTitle, Qt::ElideRight, qRound(textW));
    p.drawText(QRectF(contentLeft, curY, textW, titlePx + 6), Qt::AlignLeft | Qt::AlignVCenter, elidedTitle);
    curY += titlePx + cardH * 0.085;

    // Row 3: Fictional style stats ("Elegance +35   Boldness +50")
    if (!spec.stats.isEmpty())
    {
        QFont statFont = p.font();
        statFont.setFamily(QStringLiteral("Sans"));
        statFont.setBold(false);
        statFont.setPixelSize(qMax(12, qRound(cardH * 0.105)));
        p.setFont(statFont);
        const QFontMetrics sfm(statFont);
        qreal sx = contentLeft;
        const int maxStats = qMin<int>(3, spec.stats.size());
        for (int i = 0; i < maxStats; ++i)
        {
            const QString chip = QStringLiteral("%1 +%2").arg(spec.stats[i].first).arg(spec.stats[i].second);
            const qreal chipW = sfm.horizontalAdvance(chip) + (isRpg ? 18.0 : 12.0);
            const qreal chipH = sfm.height() + 6.0;
            if (sx + chipW > contentRight + 4.0 && i > 0)
            {
                break;
            }
            if (isRpg || !isLuxury)
            {
                p.save();
                p.setPen(QPen(QColor(accent.red(), accent.green(), accent.blue(), 110), 1.0));
                p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 34));
                p.drawRoundedRect(QRectF(sx, curY, chipW, chipH), 6.0, 6.0);
                p.setPen(QColor(232, 218, 252));
                p.drawText(QRectF(sx, curY, chipW, chipH), Qt::AlignCenter, chip);
                p.restore();
                sx += chipW + 10.0;
            }
            else
            {
                p.setPen(QColor(225, 208, 178));
                p.drawText(QRectF(sx, curY, chipW, chipH), Qt::AlignLeft | Qt::AlignVCenter, chip);
                sx += chipW + 14.0;
            }
        }
    }

    // Row 4 (bottom of card): Status ("★ EQUIPPED") on left, Price OR PRADIZE.COM pill on right (zero overlap!)
    QFont statusFont = p.font();
    statusFont.setBold(true);
    statusFont.setPixelSize(qMax(11, qRound(cardH * 0.095)));
    statusFont.setLetterSpacing(QFont::PercentageSpacing, 108.0);
    p.setFont(statusFont);
    const qreal bottomH = statusFont.pixelSize() + 10.0;
    const qreal bottomY = cardRect.bottom() - padY - bottomH;
    const QString statusTxt = spec.statusLabel.trimmed().isEmpty()
        ? QStringLiteral("EQUIPPED")
        : spec.statusLabel.trimmed().toUpper();
    const QString domainTxt = spec.websiteDomain.trimmed().toUpper();

    qreal rightPillW = 0.0;
    if (spec.showPrice && !spec.priceText.trimmed().isEmpty())
    {
        const QString pTxt = spec.priceText.trimmed();
        const QFontMetrics pfm(statusFont);
        const qreal pw = pfm.horizontalAdvance(pTxt) + 20.0;
        const QRectF pRect(contentRight - pw, bottomY, pw, bottomH);
        p.save();
        p.setPen(QPen(accent, 1.3));
        p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 55));
        p.drawRoundedRect(pRect, bottomH / 2.0, bottomH / 2.0);
        p.setPen(QColor(255, 255, 255));
        p.drawText(pRect, Qt::AlignCenter, pTxt);
        p.restore();
        rightPillW = pw + 10.0;
    }
    else if (!domainTxt.isEmpty())
    {
        const QFontMetrics wfm(statusFont);
        const qreal ww = wfm.horizontalAdvance(domainTxt) + 20.0;
        const QRectF wRect(contentRight - ww, bottomY, ww, bottomH);
        p.save();
        p.setPen(QPen(accent, 1.4));
        p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 68));
        p.drawRoundedRect(wRect, bottomH / 2.0, bottomH / 2.0);
        p.setPen(QColor(255, 255, 255));
        p.drawText(wRect, Qt::AlignCenter, domainTxt);
        p.restore();
        rightPillW = ww + 10.0;
    }

    const qreal leftFooterW = qMax(48.0, textW - rightPillW);
    const bool showDomainInLeft = (spec.showPrice && !spec.priceText.trimmed().isEmpty() && !domainTxt.isEmpty());
    const QString baseStatus = isRpg ? (QStringLiteral("★ ") + statusTxt) : statusTxt;
    const QString leftFooterTxt = showDomainInLeft
        ? QStringLiteral("%1 • %2").arg(baseStatus, domainTxt)
        : baseStatus;
    QFont leftStatusFont = statusFont;
    int lsPx = leftStatusFont.pixelSize();
    while (lsPx > 9 && QFontMetrics(leftStatusFont).horizontalAdvance(leftFooterTxt) > leftFooterW)
    {
        --lsPx;
        leftStatusFont.setPixelSize(lsPx);
    }
    p.setFont(leftStatusFont);
    p.setPen(isLuxury ? QColor(235, 205, 140) : QColor(248, 250, 252));
    p.drawText(QRectF(contentLeft, bottomY, leftFooterW, bottomH),
               Qt::AlignLeft | Qt::AlignVCenter,
               QFontMetrics(leftStatusFont).elidedText(leftFooterTxt, Qt::ElideRight, qRound(leftFooterW)));

    p.end();
    return img;
}

QImage UpgradeOverlayComposer::renderTextCueLayer(const TextCue &cue, int canvasWidth, int canvasHeight)
{
    const int w = qMax(240, canvasWidth);
    const int h = qMax(240, canvasHeight);
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    const QString text = cue.text.trimmed();
    if (text.isEmpty())
    {
        return img;
    }

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const bool isHook = (cue.placement == QLatin1String("hook"));
    const bool isCta = (cue.placement == QLatin1String("cta"));
    const bool isEleganceQuote = (cue.placement == QLatin1String("elegance_quote"));
    const bool isBrandTop = (cue.placement == QLatin1String("brand_top"));
    const bool isJobSub = (cue.placement == QLatin1String("job_sub"));
    const bool isGamingTag = (cue.placement == QLatin1String("gaming_tag")
                              || cue.placement == QLatin1String("gaming_tag_lower"));
    const bool isGamingTagLower = (cue.placement == QLatin1String("gaming_tag_lower"));
    const bool isQuadrantGrid = (cue.placement == QLatin1String("quadrant_grid"));

    if (isEleganceQuote)
    {
        // Editorial Georgia Serif quote with crisp outline/shadow and zero heavy box,
        // centered at y=58% (safely below faces/arms, above heels & TikTok bottom UI, clear of right icons).
        QFont qf(QStringLiteral("Georgia"));
        qf.setStyleHint(QFont::Serif);
        qf.setBold(true);
        qf.setPixelSize(qMax(22, qRound(w * 0.056)));
        p.setFont(qf);
        const int marginX = qRound(w * 0.11);
        const int maxW = qMax(120, w - 2 * marginX);
        const QRect bounds = QFontMetrics(qf).boundingRect(
            QRect(0, 0, maxW, h / 3),
            Qt::AlignCenter | Qt::TextWordWrap,
            text);
        const int boxW = qMin(maxW, bounds.width() + 24);
        const int boxH = bounds.height() + 16;
        const int boxY = qBound(qRound(h * 0.28), qRound(h * 0.58) - boxH / 2, qRound(h * 0.70) - boxH);
        const QRect textRect((w - boxW) / 2, boxY, boxW, boxH);

        p.setPen(QColor(8, 10, 16, 225));
        for (const QPoint &off : {QPoint(-2, 0), QPoint(2, 0), QPoint(0, -2), QPoint(0, 2),
                                  QPoint(-2, 2), QPoint(2, 2), QPoint(0, 4), QPoint(2, 4)})
        {
            p.drawText(textRect.translated(off), Qt::AlignCenter | Qt::TextWordWrap, text);
        }
        p.setPen(QColor(255, 253, 248));
        p.drawText(textRect, Qt::AlignCenter | Qt::TextWordWrap, text);
        p.end();
        return img;
    }

    if (isQuadrantGrid)
    {
        // Draws crisp 1 / 2 / 3 / 4 luxury circular pills in each quadrant of a 2x2 grid.
        const int halfW = w / 2;
        const int halfH = h / 2;
        const int badgeSide = qMax(36, qRound(w * 0.072));
        const int insetX = qMax(14, qRound(w * 0.028));
        const int insetY = qMax(18, qRound(h * 0.020));
        const QPoint anchors[4] = {
            QPoint(insetX, qRound(h * 0.195)),
            QPoint(halfW + insetX, qRound(h * 0.195)),
            QPoint(insetX, halfH + insetY),
            QPoint(halfW + insetX, halfH + insetY)
        };
        QFont nf(QStringLiteral("Sans"));
        nf.setBold(true);
        nf.setPixelSize(qMax(18, qRound(badgeSide * 0.56)));
        p.setFont(nf);
        for (int qi = 0; qi < 4; ++qi)
        {
            const QRectF r(anchors[qi].x(), anchors[qi].y(), badgeSide, badgeSide);
            p.setPen(QPen(QColor(235, 205, 140, 230), 2.0));
            p.setBrush(QColor(14, 14, 20, 215));
            p.drawEllipse(r);
            p.setPen(QColor(255, 255, 255));
            p.drawText(r, Qt::AlignCenter, QString::number(qi + 1));
        }
        p.end();
        return img;
    }

    if (isBrandTop)
    {
        // Pinned editorial luxury header ("pradize.com") safely inside TikTok's top zone.
        QFont bf(QStringLiteral("Serif"));
        bf.setBold(true);
        bf.setLetterSpacing(QFont::PercentageSpacing, 114.0);
        bf.setPixelSize(qMax(22, qRound(w * 0.056)));
        p.setFont(bf);
        const QFontMetrics fm(bf);
        const int padX = qMax(20, w / 24);
        const int padY = qMax(8, h / 110);
        const int boxW = qMin(w - 40, fm.horizontalAdvance(text) + 2 * padX);
        const int boxH = fm.height() + 2 * padY;
        const QRect pill((w - boxW) / 2, qRound(h * 0.132), boxW, boxH);
        p.setPen(QPen(QColor(235, 205, 140, 215), 1.6));
        p.setBrush(QColor(14, 13, 20, 212));
        p.drawRoundedRect(pill, boxH / 2.0, boxH / 2.0);
        p.setPen(QColor(255, 250, 240));
        p.drawText(pill, Qt::AlignCenter, text);
        p.end();
        return img;
    }

    if (isJobSub)
    {
        // Bold career / job title directly below brand_top (e.g. "CEO", "CORPORATE LAWYER").
        QFont jf(QStringLiteral("Sans"));
        jf.setBold(true);
        jf.setLetterSpacing(QFont::PercentageSpacing, 108.0);
        jf.setPixelSize(qMax(20, qRound(w * 0.052)));
        p.setFont(jf);
        const QString upper = text.toUpper();
        const QFontMetrics fm(jf);
        const int padX = qMax(20, w / 26);
        const int padY = qMax(8, h / 120);
        const int boxW = qMin(w - 48, fm.horizontalAdvance(upper) + 2 * padX);
        const int boxH = fm.height() + 2 * padY;
        const QRect pill((w - boxW) / 2, qRound(h * 0.195), boxW, boxH);
        QLinearGradient grad(pill.topLeft(), pill.bottomRight());
        grad.setColorAt(0.0, QColor(245, 240, 232, 236));
        grad.setColorAt(1.0, QColor(228, 214, 186, 232));
        p.setPen(QPen(QColor(28, 22, 18, 220), 1.5));
        p.setBrush(grad);
        p.drawRoundedRect(pill, 12.0, 12.0);
        p.setPen(QColor(20, 16, 18));
        p.drawText(pill, Qt::AlignCenter, upper);
        p.end();
        return img;
    }

    if (isGamingTag)
    {
        // Compact gaming HUD badge naming each product in 2 crisp words (e.g., "FRIDA BOOTS").
        const QString upper = text.toUpper();
        QFont eyef(QStringLiteral("Sans"));
        eyef.setBold(true);
        eyef.setLetterSpacing(QFont::PercentageSpacing, 118.0);
        eyef.setPixelSize(qMax(11, qRound(w * 0.022)));

        QFont mainf(QStringLiteral("Sans"));
        mainf.setBold(true);
        const QString eyebrow = QStringLiteral("EQUIPPED  •  PRADIZE.COM");
        const int padX = qMax(22, w / 24);
        const int padY = qMax(12, h / 95);
        const int maxBoxW = qRound(w * 0.86);
        const int maxInnerW = qMax(120, maxBoxW - 2 * padX);
        int mainPx = qMax(20, qRound(w * 0.052));
        mainf.setPixelSize(mainPx);
        while (mainPx > 14
               && qMax(QFontMetrics(mainf).horizontalAdvance(upper),
                       QFontMetrics(mainf).boundingRect(upper).width()) > maxInnerW - 8)
        {
            --mainPx;
            mainf.setPixelSize(mainPx);
        }
        const int mainW = qMax(QFontMetrics(mainf).horizontalAdvance(upper),
                               QFontMetrics(mainf).boundingRect(upper).width());
        const int textW = qMax(mainW + 12,
                               QFontMetrics(eyef).horizontalAdvance(eyebrow) + 8);
        const int boxW = qMin(maxBoxW, textW + 2 * padX);
        const int boxH = QFontMetrics(eyef).height() + QFontMetrics(mainf).height() + 2 * padY + 6;
        const QRectF cardRect(
            isGamingTagLower ? ((w - boxW) / 2.0) : qRound(w * 0.07),
            isGamingTagLower ? qRound(h * 0.770) : qRound(h * 0.67),
            boxW, boxH);
        const QColor accent(196, 152, 244);

        // Glow + dark RPG backdrop
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 42));
        p.drawRoundedRect(cardRect.adjusted(-4, -3, 4, 5), 14.0, 14.0);

        QLinearGradient bg(cardRect.topLeft(), cardRect.bottomRight());
        bg.setColorAt(0.0, QColor(18, 16, 36, 236));
        bg.setColorAt(1.0, QColor(34, 18, 52, 230));
        p.setBrush(bg);
        p.setPen(QPen(accent, 2.0));
        p.drawRoundedRect(cardRect, 11.0, 11.0);

        // RPG corner brackets
        p.setPen(QPen(QColor(245, 198, 86), 2.6));
        const qreal bl = 11.0;
        const QRectF r = cardRect.adjusted(4, 4, -4, -4);
        p.drawLine(r.topLeft(), r.topLeft() + QPointF(bl, 0));
        p.drawLine(r.topLeft(), r.topLeft() + QPointF(0, bl));
        p.drawLine(r.bottomRight(), r.bottomRight() + QPointF(-bl, 0));
        p.drawLine(r.bottomRight(), r.bottomRight() + QPointF(0, -bl));

        p.setFont(eyef);
        p.setPen(QColor(245, 198, 86));
        p.drawText(QRectF(cardRect.left() + padX, cardRect.top() + padY,
                          cardRect.width() - 2 * padX, QFontMetrics(eyef).height() + 2),
                   Qt::AlignLeft | Qt::AlignVCenter, eyebrow);

        p.setFont(mainf);
        p.setPen(QColor(255, 255, 255));
        p.drawText(QRectF(cardRect.left() + padX,
                          cardRect.top() + padY + QFontMetrics(eyef).height() + 4,
                          cardRect.width() - 2 * padX, QFontMetrics(mainf).height() + 4),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(mainf).elidedText(upper, Qt::ElideRight, qRound(cardRect.width() - 2 * padX)));
        p.end();
        return img;
    }

    QFont font(QStringLiteral("Sans"));
    font.setBold(true);
    font.setPixelSize(qMax(18, qRound(w * (isHook ? 0.052 : (isCta ? 0.048 : 0.042)))));
    p.setFont(font);

    const int marginX = qRound(w * 0.09);
    const int maxTextW = w - 2 * marginX;
    const QRect bounds = QFontMetrics(font).boundingRect(
        QRect(0, 0, maxTextW, h / 3),
        Qt::AlignCenter | Qt::TextWordWrap,
        text);
    const int padX = qMax(16, w / 28);
    const int padY = qMax(10, h / 64);
    const int boxW = qMin(w - 24, bounds.width() + 2 * padX);
    const int boxH = bounds.height() + 2 * padY;

    int boxY = qRound(h * 0.78) - boxH / 2;
    if (isHook)
    {
        boxY = qRound(h * 0.145);
    }
    else if (isCta)
    {
        boxY = qRound(h * 0.50) - boxH / 2;
    }
    const QRect pillRect((w - boxW) / 2, qBound(24, boxY, h - boxH - 24), boxW, boxH);

    p.setPen(isCta ? QPen(QColor(218, 185, 118, 210), 1.8) : Qt::NoPen);
    p.setBrush(isCta ? QColor(20, 14, 28, 224) : QColor(14, 16, 22, 198));
    p.drawRoundedRect(pillRect, 14.0, 14.0);

    p.setPen(QColor(255, 255, 255));
    p.drawText(pillRect.adjusted(padX, padY, -padX, -padY),
               Qt::AlignCenter | Qt::TextWordWrap,
               text);
    p.end();
    return img;
}

bool UpgradeOverlayComposer::renderOverlayPreview(const QString &baseFramePath,
                                                  const UpgradeOverlaySpec &spec,
                                                  const QString &outputPngPath,
                                                  QString *outError)
{
    QImage base;
    if (!baseFramePath.isEmpty() && QFileInfo::exists(baseFramePath))
    {
        QImageReader reader(baseFramePath);
        reader.setAutoTransform(true);
        base = reader.read();
    }
    if (base.isNull())
    {
        base = QImage(720, 1280, QImage::Format_ARGB32_Premultiplied);
        QLinearGradient bg(0, 0, 0, 1280);
        bg.setColorAt(0.0, QColor(34, 28, 44));
        bg.setColorAt(1.0, QColor(16, 14, 22));
        QPainter bgp(&base);
        bgp.fillRect(base.rect(), bg);
        bgp.end();
    }
    else
    {
        base = base.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }

    const QImage layer = renderCardLayer(spec, base.width(), base.height());
    QPainter painter(&base);
    painter.drawImage(0, 0, layer);
    painter.end();

    if (!base.save(outputPngPath, "PNG"))
    {
        if (outError) *outError = QObject::tr("Could not save overlay preview to %1.").arg(outputPngPath);
        return false;
    }
    return true;
}

bool UpgradeOverlayComposer::resolveOrSynthesizeSfx(const QString &soundEffectId,
                                                    const QString &outputWavPath,
                                                    QString *outError)
{
    const QString id = soundEffectId.trimmed();
    if (id.isEmpty() || id == QLatin1String("none"))
    {
        return false;
    }
    if (QFileInfo::exists(id) && QFileInfo(id).isFile())
    {
        const QString err = copyAtomic(id, outputWavPath);
        if (!err.isEmpty())
        {
            if (outError) *outError = err;
            return false;
        }
        return true;
    }

    constexpr int sampleRate = 48000;
    const double durationSec = (id == QLatin1String("luxury_chime_01")) ? 0.85 : 0.78;
    const int totalSamples = qRound(durationSec * sampleRate);
    QList<double> left(totalSamples, 0.0);
    QList<double> right(totalSamples, 0.0);

    struct Note
    {
        double startSec;
        double freqHz;
        double amp;
        double decay;
        double pan; // -1 left .. +1 right
    };

    QList<Note> notes;
    if (id == QLatin1String("luxury_chime_01"))
    {
        // High-fashion bell chord (E5 - B5 - F#6 - G#6)
        notes = {
            {0.00, 659.25, 0.30, 5.2, -0.25},
            {0.04, 987.77, 0.24, 5.6, 0.25},
            {0.09, 1479.98, 0.18, 6.2, -0.15},
            {0.14, 1661.22, 0.14, 7.0, 0.15}
        };
    }
    else if (id == QLatin1String("rpg_levelup_01"))
    {
        // Clean ascending fashion-RPG item unlock arpeggio (C5 -> E5 -> G5 -> C6)
        notes = {
            {0.00, 523.25, 0.28, 10.0, -0.3},
            {0.07, 659.25, 0.28, 9.5, 0.0},
            {0.14, 783.99, 0.28, 8.5, 0.3},
            {0.21, 1046.50, 0.32, 5.0, 0.0},
            {0.21, 1567.98, 0.16, 6.5, 0.2}
        };
    }
    else
    {
        // Default signature: "pradize_unlock_01" — subtle velvet pulse + crystalline luxury shimmer
        notes = {
            {0.00, 261.63, 0.18, 12.0, 0.0},
            {0.00, 587.33, 0.26, 6.5, -0.25},
            {0.06, 880.00, 0.25, 6.0, 0.25},
            {0.12, 1174.66, 0.22, 5.2, -0.15},
            {0.18, 1760.00, 0.14, 6.8, 0.20}
        };
    }

    for (const Note &note : notes)
    {
        const int startIdx = qMax(0, qRound(note.startSec * sampleRate));
        const double lGain = std::sqrt(0.5 * (1.0 - note.pan));
        const double rGain = std::sqrt(0.5 * (1.0 + note.pan));
        for (int i = startIdx; i < totalSamples; ++i)
        {
            const double t = double(i - startIdx) / double(sampleRate);
            const double attack = qMin(1.0, t / 0.008);
            const double env = attack * std::exp(-note.decay * t);
            const double wave = std::sin(kTwoPi * note.freqHz * t)
                + 0.30 * std::sin(kTwoPi * note.freqHz * 2.0 * t) * std::exp(-4.0 * t)
                + 0.10 * std::sin(kTwoPi * note.freqHz * 3.0 * t) * std::exp(-7.0 * t);
            const double sample = note.amp * env * wave;
            left[i] += sample * lGain;
            right[i] += sample * rGain;
        }
    }

    // Soft-clip limiter + tiny tail fade-out
    const int fadeOut = qMin(totalSamples, sampleRate / 25);
    for (int i = 0; i < totalSamples; ++i)
    {
        double tail = 1.0;
        if (i >= totalSamples - fadeOut)
        {
            tail = double(totalSamples - i) / double(fadeOut);
        }
        left[i] = std::tanh(left[i] * 1.15) * tail;
        right[i] = std::tanh(right[i] * 1.15) * tail;
    }

    return writePcmWav(outputWavPath, left, right, sampleRate, outError);
}

bool UpgradeOverlayComposer::synthesizeDramaScore(const QString &presetId,
                                                  double totalDurationSec,
                                                  const QList<MoodSegment> &moodSegments,
                                                  const QString &outputWavPath,
                                                  QString *outError)
{
    const QString preset = presetId.trimmed().toLower();
    if (preset.isEmpty() || preset == QLatin1String("none"))
    {
        return false;
    }
    const double durSec = qBound(1.0, totalDurationSec, 600.0);
    constexpr int sampleRate = 48000;
    const int totalSamples = qMax(sampleRate, qRound(durSec * sampleRate));
    QList<double> left(totalSamples, 0.0);
    QList<double> right(totalSamples, 0.0);

    const bool minimalLuxury = (preset == QLatin1String("luxury_tension"));

    auto moodAt = [&](double t) -> QString {
        for (const auto &seg : moodSegments)
        {
            if (t >= seg.startSec && t < seg.endSec)
            {
                return seg.mood.isEmpty() ? QStringLiteral("tension") : seg.mood;
            }
        }
        if (!moodSegments.isEmpty())
        {
            return moodSegments.last().mood;
        }
        return (t < durSec * 0.55) ? QStringLiteral("tension") : QStringLiteral("triumph");
    };

    struct ChordVoicing
    {
        double bassHz;
        double pad1Hz;
        double pad2Hz;
        double pad3Hz;
        double pianoHz;
        double energy;
    };

    auto voicingFor = [&](const QString &mood, int barIdx) -> ChordVoicing {
        const int step = barIdx % 4;
        if (mood == QLatin1String("triumph"))
        {
            static const ChordVoicing bars[4] = {
                {87.31, 174.61, 220.00, 329.63, 523.25, 0.85},
                {98.00, 196.00, 246.94, 329.63, 587.33, 0.90},
                {110.00, 220.00, 261.63, 392.00, 659.25, 0.88},
                {146.83, 220.00, 293.66, 369.99, 739.99, 0.95}
            };
            return bars[step];
        }
        if (mood == QLatin1String("upgrade"))
        {
            static const ChordVoicing bars[4] = {
                {130.81, 196.00, 246.94, 293.66, 659.25, 0.82},
                {146.83, 220.00, 293.66, 369.99, 739.99, 0.90},
                {130.81, 196.00, 246.94, 329.63, 783.99, 0.86},
                {146.83, 220.00, 293.66, 369.99, 880.00, 0.92}
            };
            return bars[step];
        }
        if (mood == QLatin1String("resolve"))
        {
            static const ChordVoicing bars[4] = {
                {116.54, 174.61, 220.00, 293.66, 440.00, 0.72},
                {130.81, 196.00, 261.63, 329.63, 523.25, 0.78},
                {73.42, 174.61, 220.00, 329.63, 587.33, 0.80},
                {110.00, 164.81, 220.00, 293.66, 659.25, 0.76}
            };
            return bars[step];
        }
        static const ChordVoicing bars[4] = {
            {73.42, 146.83, 174.61, 220.00, 440.00, 0.65},
            {116.54, 146.83, 174.61, 233.08, 392.00, 0.62},
            {98.00, 146.83, 196.00, 233.08, 349.23, 0.66},
            {110.00, 164.81, 220.00, 261.63, 329.63, 0.68}
        };
        return bars[step];
    };

    const double barLenSec = minimalLuxury ? 2.5 : 3.2;
    const int barCount = qMax(1, int(std::ceil(durSec / barLenSec)));
    constexpr double twoPi = 2.0 * 3.14159265358979323846;

    for (int b = 0; b < barCount; ++b)
    {
        const double bStart = b * barLenSec;
        const double bEnd = qMin(durSec, (b + 1) * barLenSec + 0.65);
        const QString mood = moodAt(bStart + barLenSec * 0.35);
        const ChordVoicing cv = voicingFor(mood, b);

        const int i0 = qMax(0, qRound(bStart * sampleRate));
        const int i1 = qMin(totalSamples, qRound(bEnd * sampleRate));
        const double span = qMax(0.2, bEnd - bStart);

        for (int i = i0; i < i1; ++i)
        {
            const double t = double(i) / double(sampleRate);
            const double lt = t - bStart;
            const double fadeIn = qMin(1.0, lt / 0.55);
            const double fadeOut = qMin(1.0, (bEnd - t) / 0.65);
            const double padEnv = fadeIn * fadeOut * (0.85 + 0.15 * std::sin(twoPi * 0.25 * lt));

            const double bass = 0.24 * std::sin(twoPi * cv.bassHz * t)
                + 0.08 * std::sin(twoPi * cv.bassHz * 2.0 * t);
            const double padL = 0.14 * std::sin(twoPi * cv.pad1Hz * t)
                + 0.11 * std::sin(twoPi * (cv.pad2Hz * 1.0015) * t)
                + 0.08 * std::sin(twoPi * (cv.pad3Hz * 0.9985) * t);
            const double padR = 0.14 * std::sin(twoPi * (cv.pad1Hz * 0.999) * t)
                + 0.11 * std::sin(twoPi * (cv.pad2Hz * 0.9985) * t)
                + 0.08 * std::sin(twoPi * (cv.pad3Hz * 1.0015) * t);

            double piano = 0.0;
            const double pAge1 = lt;
            if (pAge1 >= 0.0 && pAge1 < 2.2)
            {
                const double pe = qMin(1.0, pAge1 / 0.025) * std::exp(-2.3 * pAge1);
                piano += pe * (0.14 * std::sin(twoPi * cv.pianoHz * t)
                               + 0.04 * std::sin(twoPi * cv.pianoHz * 2.0 * t));
            }
            if (!minimalLuxury && (mood == QLatin1String("triumph") || mood == QLatin1String("upgrade")))
            {
                const double pAge2 = lt - (span * 0.45);
                if (pAge2 >= 0.0 && pAge2 < 1.8)
                {
                    const double pe2 = qMin(1.0, pAge2 / 0.025) * std::exp(-2.6 * pAge2);
                    piano += pe2 * (0.10 * std::sin(twoPi * (cv.pianoHz * 1.25) * t));
                }
            }

            const double gain = cv.energy * (minimalLuxury ? 0.58 : 0.72);
            left[i] += gain * ((bass + padL) * padEnv + piano * 0.85);
            right[i] += gain * ((bass + padR) * padEnv + piano * 1.05);
        }
    }

    const double fadeInDur = qMin(0.5, durSec * 0.15);
    const double fadeOutDur = qMin(1.2, durSec * 0.25);
    for (int i = 0; i < totalSamples; ++i)
    {
        const double t = double(i) / double(sampleRate);
        double env = 1.0;
        if (fadeInDur > 0.01 && t < fadeInDur) env *= (t / fadeInDur);
        if (fadeOutDur > 0.01 && (durSec - t) < fadeOutDur) env *= qMax(0.0, (durSec - t) / fadeOutDur);
        left[i] = std::tanh(left[i] * env * 1.15) * 0.80;
        right[i] = std::tanh(right[i] * env * 1.15) * 0.80;
    }

    return writePcmWav(outputWavPath, left, right, sampleRate, outError);
}

QCoro::Task<UpgradeOverlayComposer::Result> UpgradeOverlayComposer::compose(ComposeRequest request)
{
    Result out;
    if (request.inputVideoPath.isEmpty() || !QFileInfo::exists(request.inputVideoPath))
    {
        out.error = QObject::tr("Input video does not exist for overlay composition.");
        co_return out;
    }
    if (request.outputVideoPath.isEmpty())
    {
        out.error = QObject::tr("Output video path is empty.");
        co_return out;
    }

    const VideoProbe probe = co_await probeVideo(request.inputVideoPath);
    if (!probe.error.isEmpty())
    {
        out.error = probe.error;
        co_return out;
    }

    QList<UpgradeOverlaySpec> activeCards;
    for (const auto &card : request.upgradeOverlays)
    {
        if (card.enabled && card.visualStyle != QLatin1String("none"))
        {
            activeCards.append(card);
        }
    }
    QList<TextCue> activeTexts;
    for (const auto &cue : request.textCues)
    {
        if (!cue.text.trimmed().isEmpty() && cue.endSec > cue.startSec)
        {
            activeTexts.append(cue);
        }
    }

    const bool hasVoiceOver = !request.voiceOverAudioPath.isEmpty()
        && QFileInfo::exists(request.voiceOverAudioPath)
        && QFileInfo(request.voiceOverAudioPath).size() > 256;
    // Guard against empty header-only WAV files (44-78 bytes, 0 samples) which would
    // cause `ffmpeg -stream_loop -1` to spin forever at 100% CPU.
    const bool hasMusic = !request.musicAudioPath.isEmpty()
        && QFileInfo::exists(request.musicAudioPath)
        && QFileInfo(request.musicAudioPath).size() > 1024;

    QTemporaryDir tempDir(QFileInfo(request.outputVideoPath).absolutePath() + QStringLiteral("/.overlay-XXXXXX"));
    if (!tempDir.isValid())
    {
        out.error = QObject::tr("Could not create temporary overlay composition folder.");
        co_return out;
    }

    QStringList args{QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                     QStringLiteral("-threads:v"), QStringLiteral("1"),
                     QStringLiteral("-i"), request.inputVideoPath};
    int nextInputIdx = 1;

    struct OverlayInput
    {
        int inputIdx = 0;
        double startSec = 0.0;
        double endSec = 0.0;
        double fadeIn = 0.16;
        double fadeOut = 0.20;
    };
    QList<OverlayInput> visualInputs;

    struct AudioInput
    {
        int inputIdx = 0;
        int delayMs = 0;
        double volume = 1.0;
        bool loopToDuration = false;
        bool isMusic = false;
    };
    QList<AudioInput> audioInputs;

    for (int i = 0; i < activeCards.size(); ++i)
    {
        const auto &card = activeCards[i];
        const QImage layer = renderCardLayer(card, probe.width, probe.height);
        const QString pngPath = tempDir.filePath(QStringLiteral("upgrade_card_%1.png").arg(i));
        if (!layer.save(pngPath, "PNG"))
        {
            out.error = QObject::tr("Could not write upgrade card PNG.");
            co_return out;
        }
        const double st = qBound(0.0, card.triggerTimeSec, qMax(0.0, probe.duration - 0.3));
        double maxDur = qMax(0.5, probe.duration - st);
        if (i + 1 < activeCards.size())
        {
            const double nextSt = activeCards[i + 1].triggerTimeSec;
            if (nextSt > st + 0.65)
            {
                maxDur = qMin(maxDur, nextSt - st - 0.15);
            }
        }
        const double dur = qBound(0.5, card.durationSec, maxDur);
        args << QStringLiteral("-loop") << QStringLiteral("1")
             << QStringLiteral("-t") << QString::number(dur + 0.08, 'f', 3)
             << QStringLiteral("-i") << pngPath;
        visualInputs.append(OverlayInput{nextInputIdx++, st, st + dur, 0.16, 0.22});

        if (!card.soundEffectId.isEmpty() && card.soundEffectId != QLatin1String("none"))
        {
            const QString sfxPath = tempDir.filePath(QStringLiteral("upgrade_sfx_%1.wav").arg(i));
            QString sfxErr;
            if (resolveOrSynthesizeSfx(card.soundEffectId, sfxPath, &sfxErr))
            {
                args << QStringLiteral("-i") << sfxPath;
                audioInputs.append(AudioInput{nextInputIdx++, qRound(st * 1000.0), card.sfxVolume, false});
            }
        }
    }

    for (int i = 0; i < activeTexts.size(); ++i)
    {
        const auto &cue = activeTexts[i];
        const QImage layer = renderTextCueLayer(cue, probe.width, probe.height);
        const QString pngPath = tempDir.filePath(QStringLiteral("text_cue_%1.png").arg(i));
        if (!layer.save(pngPath, "PNG"))
        {
            continue;
        }
        const double st = qBound(0.0, cue.startSec, qMax(0.0, probe.duration - 0.2));
        const double en = qBound(st + 0.25, cue.endSec, probe.duration);
        args << QStringLiteral("-loop") << QStringLiteral("1")
             << QStringLiteral("-t") << QString::number(en - st + 0.08, 'f', 3)
             << QStringLiteral("-i") << pngPath;
        visualInputs.append(OverlayInput{nextInputIdx++, st, en, 0.10, 0.12});
    }

    if (hasVoiceOver)
    {
        args << QStringLiteral("-i") << request.voiceOverAudioPath;
        audioInputs.append(AudioInput{nextInputIdx++, 0, 1.0, false});
    }
    if (hasMusic)
    {
        args << QStringLiteral("-stream_loop") << QStringLiteral("-1")
             << QStringLiteral("-i") << request.musicAudioPath;
        audioInputs.append(AudioInput{nextInputIdx++, 0, qBound(0.05, request.musicVolume, 1.0), true, true});
    }

    if (visualInputs.isEmpty() && audioInputs.isEmpty())
    {
        if (QFileInfo(request.inputVideoPath).canonicalFilePath()
            != QFileInfo(request.outputVideoPath).canonicalFilePath())
        {
            const QString copyErr = copyAtomic(request.inputVideoPath, request.outputVideoPath);
            if (!copyErr.isEmpty())
            {
                out.error = copyErr;
                co_return out;
            }
        }
        out.outputPath = request.outputVideoPath;
        co_return out;
    }

    QStringList filters;
    QString curVideoLabel = QStringLiteral("0:v:0");
    if (!visualInputs.isEmpty())
    {
        filters << QStringLiteral("[0:v:0]format=rgba[vbase]");
        curVideoLabel = QStringLiteral("vbase");
        for (int i = 0; i < visualInputs.size(); ++i)
        {
            const auto &vi = visualInputs[i];
            const double fadeOutStart = qMax(vi.startSec, vi.endSec - vi.fadeOut);
            const QString ovLbl = QStringLiteral("ov%1").arg(i);
            const QString outLbl = (i == visualInputs.size() - 1)
                ? QStringLiteral("vout_rgba")
                : QStringLiteral("vstep%1").arg(i);
            // Decode each image for its visible interval, not once per frame
            // of the entire film. Align its timestamps before applying fades.
            filters << QStringLiteral("[%1:v]format=rgba,setpts=PTS-STARTPTS+%2/TB,"
                                      "fade=t=in:st=%2:d=%3:alpha=1,"
                                      "fade=t=out:st=%4:d=%5:alpha=1[%6]")
                .arg(vi.inputIdx)
                .arg(QString::number(vi.startSec, 'f', 3))
                .arg(QString::number(vi.fadeIn, 'f', 3))
                .arg(QString::number(fadeOutStart, 'f', 3))
                .arg(QString::number(vi.fadeOut, 'f', 3))
                .arg(ovLbl);
            filters << QStringLiteral("[%1][%2]overlay=0:0:eof_action=pass:repeatlast=0:enable='between(t,%3,%4)'[%5]")
                .arg(curVideoLabel, ovLbl,
                     QString::number(vi.startSec, 'f', 3),
                     QString::number(vi.endSec, 'f', 3),
                     outLbl);
            curVideoLabel = outLbl;
        }
        filters << QStringLiteral("[%1]format=yuv420p[vfinal]").arg(curVideoLabel);
        curVideoLabel = QStringLiteral("vfinal");
    }

    QString finalAudioMap;
    if (!audioInputs.isEmpty())
    {
        QStringList mixLabels;
        const bool canDuckMusic = hasMusic && request.duckMusicUnderDialogue && (probe.hasAudio || hasVoiceOver);
        int musicDuckKeyCount = 0;
        if (canDuckMusic)
        {
            for (const auto &ai : audioInputs)
            {
                if (ai.isMusic) ++musicDuckKeyCount;
            }
        }

        if (probe.hasAudio)
        {
            if (musicDuckKeyCount > 0)
            {
                filters << QStringLiteral("[0:a:0]aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo,"
                                          "apad,atrim=duration=%1,asetpts=PTS-STARTPTS,asplit=2[aorig][aduckkey]")
                    .arg(QString::number(probe.duration, 'f', 4));
            }
            else
            {
                filters << QStringLiteral("[0:a:0]aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo,"
                                          "apad,atrim=duration=%1,asetpts=PTS-STARTPTS[aorig]")
                    .arg(QString::number(probe.duration, 'f', 4));
            }
            mixLabels << QStringLiteral("[aorig]");
        }
        else
        {
            filters << QStringLiteral("anullsrc=r=48000:cl=stereo,atrim=duration=%1,asetpts=PTS-STARTPTS[aorig]")
                .arg(QString::number(probe.duration, 'f', 4));
            mixLabels << QStringLiteral("[aorig]");
        }

        bool duckKeyConsumed = false;
        for (int i = 0; i < audioInputs.size(); ++i)
        {
            const auto &ai = audioInputs[i];
            const QString lbl = QStringLiteral("am%1").arg(i);
            const bool duckThis = ai.isMusic && musicDuckKeyCount > 0 && probe.hasAudio && !duckKeyConsumed;
            const QString rawLbl = duckThis ? QStringLiteral("amraw%1").arg(i) : lbl;
            QString chain = QStringLiteral("[%1:a]aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo,volume=%2")
                .arg(ai.inputIdx)
                .arg(QString::number(ai.volume, 'f', 3));
            if (ai.delayMs > 0)
            {
                chain += QStringLiteral(",adelay=%1|%1").arg(ai.delayMs);
            }
            chain += QStringLiteral(",apad,atrim=duration=%1,asetpts=PTS-STARTPTS[%2]")
                .arg(QString::number(probe.duration, 'f', 4), rawLbl);
            filters << chain;
            if (duckThis)
            {
                duckKeyConsumed = true;
                // Automatically duck background drama music under spoken actor dialogue & foreground audio!
                filters << QStringLiteral("[%1][aduckkey]sidechaincompress=threshold=0.025:ratio=4.5:attack=60:release=320:makeup=1[%2]")
                    .arg(rawLbl, lbl);
            }
            mixLabels << QStringLiteral("[%1]").arg(lbl);
        }

        filters << QStringLiteral("%1amix=inputs=%2:duration=first:dropout_transition=0:normalize=0,"
                                  "alimiter=limit=0.95[afinal]")
            .arg(mixLabels.join(QString{}))
            .arg(mixLabels.size());
        finalAudioMap = QStringLiteral("[afinal]");
    }

    const QString tempOut = tempDir.filePath(QStringLiteral("composed.mp4"));
    args << QStringLiteral("-filter_complex_threads") << QStringLiteral("1")
         << QStringLiteral("-filter_complex") << filters.join(QLatin1Char(';'));

    if (!visualInputs.isEmpty())
    {
        args << QStringLiteral("-map") << QStringLiteral("[%1]").arg(curVideoLabel)
             << QStringLiteral("-c:v") << QStringLiteral("libx264")
             << QStringLiteral("-threads:v") << QStringLiteral("2")
             << QStringLiteral("-preset") << QStringLiteral("fast")
             << QStringLiteral("-crf") << QStringLiteral("18")
             << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
    }
    else
    {
        args << QStringLiteral("-map") << QStringLiteral("0:v:0")
             << QStringLiteral("-c:v") << QStringLiteral("copy");
    }

    if (!finalAudioMap.isEmpty())
    {
        args << QStringLiteral("-map") << finalAudioMap
             << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("192k");
    }
    else if (probe.hasAudio)
    {
        args << QStringLiteral("-map") << QStringLiteral("0:a:0?")
             << QStringLiteral("-c:a") << QStringLiteral("copy");
    }
    else
    {
        args << QStringLiteral("-an");
    }

    args << QStringLiteral("-movflags") << QStringLiteral("+faststart") << tempOut;

    const auto ffRes = co_await runCommandAsync(QStringLiteral("ffmpeg"), args, 600000);
    if (!ffRes.error.isEmpty())
    {
        out.error = ffRes.error;
        co_return out;
    }

    const QString pubErr = copyAtomic(tempOut, request.outputVideoPath);
    if (!pubErr.isEmpty())
    {
        out.error = pubErr;
        co_return out;
    }
    out.outputPath = request.outputVideoPath;
    out.appliedOverlay = !visualInputs.isEmpty();
    out.appliedAudio = !audioInputs.isEmpty();
    co_return out;
}

QCoro::Task<UpgradeOverlayComposer::Result> UpgradeOverlayComposer::synthesizeVoiceOver(
    QString text, QString outputWavPath, QString voiceHint)
{
    Result out;
    const QString clean = text.trimmed();
    if (clean.isEmpty())
    {
        out.error = QObject::tr("Voice-over text is empty.");
        co_return out;
    }

    // 1. Prefer edge-tts CLI if installed
    if (!QStandardPaths::findExecutable(QStringLiteral("edge-tts")).isEmpty())
    {
        const QString mp3Tmp = outputWavPath + QStringLiteral(".mp3");
        const QStringList edgeArgs{
            QStringLiteral("--voice"), voiceHint.isEmpty() ? QStringLiteral("en-US-JennyNeural") : voiceHint,
            QStringLiteral("--text"), clean,
            QStringLiteral("--write-media"), mp3Tmp};
        const auto res = co_await runCommandAsync(QStringLiteral("edge-tts"), edgeArgs, 60000);
        if (res.error.isEmpty() && QFileInfo::exists(mp3Tmp))
        {
            const QStringList convArgs{
                QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                QStringLiteral("-i"), mp3Tmp, QStringLiteral("-ar"), QStringLiteral("48000"),
                QStringLiteral("-ac"), QStringLiteral("2"), outputWavPath};
            const auto conv = co_await runCommandAsync(QStringLiteral("ffmpeg"), convArgs, 30000);
            QFile::remove(mp3Tmp);
            if (conv.error.isEmpty() && QFileInfo::exists(outputWavPath))
            {
                out.outputPath = outputWavPath;
                out.appliedAudio = true;
                co_return out;
            }
        }
    }

    // 2. Fallback: espeak-ng or espeak if installed
    const QStringList ttsBins{QStringLiteral("espeak-ng"), QStringLiteral("espeak")};
    for (const QString &bin : ttsBins)
    {
        if (!QStandardPaths::findExecutable(bin).isEmpty())
        {
            const QStringList ttsArgs{QStringLiteral("-w"), outputWavPath, clean};
            const auto res = co_await runCommandAsync(bin, ttsArgs, 30000);
            if (res.error.isEmpty() && QFileInfo::exists(outputWavPath))
            {
                out.outputPath = outputWavPath;
                out.appliedAudio = true;
                co_return out;
            }
        }
    }

    out.error = QObject::tr("No local TTS tool installed (install edge-tts or espeak-ng, or attach a custom voice-over file).");
    co_return out;
}

QCoro::Task<UpgradeOverlayComposer::Result> UpgradeOverlayComposer::captureWebsiteClip(
    QString url, QString outputMp4Path, double durationSec, int width, int height)
{
    Result out;
    if (url.trimmed().isEmpty())
    {
        out.error = QObject::tr("Website capture URL is empty.");
        co_return out;
    }
    const QString scriptPath = QDir(QStringLiteral(VIDEO_GEN_SCRIPT_DIR))
        .filePath(QStringLiteral("capture_website_video.py"));
    if (!QFileInfo::exists(scriptPath))
    {
        out.error = QObject::tr("Website capture worker missing: %1").arg(scriptPath);
        co_return out;
    }
    const QStringList capArgs{
        scriptPath,
        QStringLiteral("--url"), url.trimmed(),
        QStringLiteral("--output"), outputMp4Path,
        QStringLiteral("--duration"), QString::number(qBound(2.0, durationSec, 12.0), 'f', 1),
        QStringLiteral("--width"), QString::number(qMax(360, width)),
        QStringLiteral("--height"), QString::number(qMax(640, height))};
    const auto res = co_await runCommandAsync(QStringLiteral("python3"), capArgs, 120000);
    if (!res.error.isEmpty())
    {
        out.error = res.error;
        co_return out;
    }
    const QJsonObject obj = QJsonDocument::fromJson(res.stdOut.trimmed()).object();
    const QString video = obj.value(QStringLiteral("video")).toString();
    if (!video.isEmpty() && QFileInfo::exists(video))
    {
        out.outputPath = video;
        co_return out;
    }
    out.error = obj.value(QStringLiteral("error")).toString(QObject::tr("Website capture did not produce a video."));
    co_return out;
}
