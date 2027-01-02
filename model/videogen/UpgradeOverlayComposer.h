#ifndef UPGRADEOVERLAYCOMPOSER_H
#define UPGRADEOVERLAYCOMPOSER_H

#include <QCoro/QCoroTask>
#include <QImage>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

// Deterministic renderer and FFmpeg composer for Pradize signature outfit-upgrade
// overlays (luxury_upgrade / luxury_gaming / gaming_rpg), synthesized unlock SFX,
// optional timed subtitles / brand CTA cards, optional TTS voice-over, and optional
// Playwright website-discovery capture clips.
class UpgradeOverlayComposer
{
public:
    struct UpgradeOverlaySpec
    {
        bool enabled = false;
        // "none" | "luxury_upgrade" | "luxury_gaming" | "gaming_rpg"
        QString visualStyle = QStringLiteral("luxury_gaming");
        QString eyebrow = QStringLiteral("STYLE UPGRADE / ITEM UNLOCKED");
        QString brandName = QStringLiteral("PRADIZE");
        QString websiteDomain;     // Optional prominent site badge (e.g. "pradize.com")
        QString productName;       // Custom short name, e.g. "Savina"
        QString productType;       // e.g. "Heels", "Boots", "Sandals"
        bool showPrice = false;    // Optional A/B toggle for showing product price
        QString priceText;         // e.g. "49.99 €"
        QString classification;    // Optional creative rarity: Classic / Rare / Epic / Legendary
        QList<QPair<QString, int>> stats; // Fictional style stats, e.g. {"Elegance", 35}
        QString statusLabel = QStringLiteral("EQUIPPED");
        QString thumbnailPath;     // Optional catalog photo shown inside the card
        double triggerTimeSec = 0.0;
        double durationSec = 3.6;
        // "none" | "pradize_unlock_01" | "luxury_chime_01" | "rpg_levelup_01" | custom file path
        QString soundEffectId = QStringLiteral("pradize_unlock_01");
        double sfxVolume = 0.85;

        QJsonObject toJson() const;
        static UpgradeOverlaySpec fromJson(const QJsonObject &obj);
        static UpgradeOverlaySpec fromProduct(const QJsonObject &product,
                                              const QString &visualStyle = QStringLiteral("luxury_gaming"),
                                              bool showPrice = false);
        static QList<QPair<QString, int>> defaultStatsForProduct(const QJsonObject &product);
        static QString defaultClassificationForProduct(const QJsonObject &product);
    };

    struct TextCue
    {
        QString text;
        double startSec = 0.0;
        double endSec = 2.0;
        // "subtitle" (lower-middle) | "hook" (upper-safe) | "cta" (center-lower brand card)
        // | "elegance_quote" (clean Georgia serif quote with soft shadow, lower-center, no box — clear of faces & heels)
        // | "brand_top" (pinned pradize.com luxury header) | "job_sub" (career title directly below brand_top)
        // | "gaming_tag" (compact 2-word gaming HUD tag with RPG brackets & pradize.com micro-badge)
        // | "gaming_tag_lower" (same compact gaming HUD tag centered below full-width 1:1 showcase frames)
        // | "quadrant_grid" (subtle 1/2/3/4 numbered badges for a 2x2 winner video grid)
        QString placement = QStringLiteral("subtitle");

        QJsonObject toJson() const;
        static TextCue fromJson(const QJsonObject &obj);
    };

    struct MoodSegment
    {
        double startSec = 0.0;
        double endSec = 4.0;
        // "tension" | "humiliation" | "resolve" | "upgrade" | "triumph"
        QString mood = QStringLiteral("tension");
    };

    struct ComposeRequest
    {
        QString inputVideoPath;
        QString outputVideoPath;
        QList<UpgradeOverlaySpec> upgradeOverlays;
        QList<TextCue> textCues;
        QString voiceOverAudioPath; // Optional pre-recorded or synthesized narration audio
        QString musicAudioPath;     // Optional background music track (ducked when SFX/VO/dialogue play)
        double musicVolume = 0.22;
        bool duckMusicUnderDialogue = true;
    };

    struct Result
    {
        QString outputPath;
        bool appliedOverlay = false;
        bool appliedAudio = false;
        QString error;
    };

    // Renders a transparent RGBA overlay frame (canvasWidth x canvasHeight) with the
    // styled upgrade card placed cleanly in TikTok's safe zone.
    static QImage renderCardLayer(const UpgradeOverlaySpec &spec, int canvasWidth, int canvasHeight);

    // Renders a transparent RGBA text/subtitle/CTA layer cleanly via Qt typography.
    static QImage renderTextCueLayer(const TextCue &cue, int canvasWidth, int canvasHeight);

    // Fast synchronous single-frame preview helper for the Story Studio UI.
    static bool renderOverlayPreview(const QString &baseFramePath,
                                     const UpgradeOverlaySpec &spec,
                                     const QString &outputPngPath,
                                     QString *outError = nullptr);

    // Pure-C++ 48kHz stereo 16-bit PCM WAV synthesizer for branded unlock SFX presets
    // (or copies/validates a custom audio path).
    static bool resolveOrSynthesizeSfx(const QString &soundEffectId,
                                       const QString &outputWavPath,
                                       QString *outError = nullptr);

    // Pure-C++ 48kHz stereo 16-bit PCM WAV synthesizer for subtle cinematic drama music beds
    // ("dramabox_cinematic" | "luxury_tension") following the story's mood arc (tension -> upgrade -> triumph).
    static bool synthesizeDramaScore(const QString &presetId,
                                     double totalDurationSec,
                                     const QList<MoodSegment> &moodSegments,
                                     const QString &outputWavPath,
                                     QString *outError = nullptr);

    // Composites upgrade overlay card(s), optional text/CTA cues, synthesized unlock SFX,
    // optional voice-over, and optional background music via FFmpeg.
    static QCoro::Task<Result> compose(ComposeRequest request);

    // Optional local TTS synthesis (tries edge-tts, piper, espeak-ng, espeak in order).
    // Returns empty outputPath with diagnostic message if no local TTS engine is installed.
    static QCoro::Task<Result> synthesizeVoiceOver(QString text,
                                                   QString outputWavPath,
                                                   QString voiceHint = QStringLiteral("en-US-JennyNeural"));

    // Records a smooth vertical 9:16 screen-capture clip of a real website URL via Playwright
    // (model/videogen/capture_website_video.py), normalized to H.264 MP4 for FFmpeg merge.
    static QCoro::Task<Result> captureWebsiteClip(QString url,
                                                  QString outputMp4Path,
                                                  double durationSec = 4.0,
                                                  int width = 720,
                                                  int height = 1280);
};

#endif // UPGRADEOVERLAYCOMPOSER_H
