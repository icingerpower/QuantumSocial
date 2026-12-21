#ifndef STORYSCHEMAS_H
#define STORYSCHEMAS_H

#include "model/videogen/UpgradeOverlayComposer.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>

namespace Storytelling
{

struct StoryTemplateInfo
{
    QString id;
    QString name;
    QString description;
    QString emotionalTerritory;      // distinction | empowerment | recognition
    QString primaryTransformation;   // e.g. ordinary_to_extraordinary
    QString secondaryTransformation; // e.g. insecurity_to_confidence
    QString narrativeMechanism;      // e.g. outfit_upgrade | status_reversal | curiosity_reveal
    int defaultShotCount = 4;
    int targetDurationSec = 20;
    bool suggestUpgradeOverlay = true;
    bool suggestSpokenDialogue = false;
    QString defaultMusicPreset = QStringLiteral("none");
};

QList<StoryTemplateInfo> availableTemplates();
StoryTemplateInfo templateById(const QString &id);

struct ScriptScore
{
    int openingHook = 0;             // 0..10 (weight 15%)
    int curiosityRetention = 0;      // 0..10 (weight 15%)
    int emotionalTransformation = 0; // 0..10 (weight 15%)
    int originality = 0;             // 0..10 (weight 10%)
    int causality = 0;               // 0..10 (weight 10%)
    int payoff = 0;                  // 0..10 (weight 10%)
    int productDesirability = 0;     // 0..10 (weight 10%)
    int shareability = 0;            // 0..10 (weight 5%)
    int productionFeasibility = 0;   // 0..10 (weight 10%)
    int totalScore = 0;              // Weighted 0..100
    QString verdict;                 // "rewrite" (<60) | "improve" (60..79) | "approved" (>=80)
    QString feedback;

    void recomputeWeightedTotal();
    QJsonObject toJson() const;
    static ScriptScore fromJson(const QJsonObject &obj);
};

struct FeaturedProduct
{
    QString productId;
    QString displayName;
    QString productType;
    QString brand;                 // e.g. "Pradize" for real catalog/manual items; empty for invented non-Pradize props
    QString priceText;
    QString productUrl;
    QStringList imagePaths;
    QString styledCardThumbPath;   // Regenerated 1:1 Upgrade Card thumbnail matching video protagonist + film style
    bool isInventedProp = false;   // true = imagined supporting item invented by the creative team (NOT from Pradize)
    QString visualDescription;     // Visual appearance details so invented items stay consistent across clips
    QString upgradeClassification; // Optional per-product rarity/classification for upgrade card
    QList<QPair<QString, int>> upgradeStats; // Optional per-product style stats for upgrade card

    QJsonObject toJson() const;
    static FeaturedProduct fromJson(const QJsonObject &obj);
    static FeaturedProduct fromCatalogProduct(const QJsonObject &prod);
};

struct StoryCharacter
{
    QString characterId;           // e.g. "heroine", "rival", "vip"
    QString name;                  // e.g. "Elena", "Camille", "Julian"
    QString role;                  // protagonist | antagonist | ally | vip | love_interest
    QString appearanceDescription; // Face, hair, age, ethnicity/casting, recurring wardrobe
    QString voiceProfile;          // Locked voice timbre & cadence for Google Flow native speech
    QString referenceImagePath;    // Local portrait PNG (heroine syncs with ProductionBible::characterImagePath)
    bool approved = false;

    QJsonObject toJson() const;
    static StoryCharacter fromJson(const QJsonObject &obj);
};

struct StoryLocation
{
    QString locationId;         // e.g. "plaza", "boutique", "restaurant"
    QString name;               // e.g. "Modern Downtown Plaza"
    QString visualDescription;  // Architecture, furniture, palette, crowd level
    QString lightingStyle;      // Time of day, lighting tone for this setting
    QString referenceImagePath; // Local generated location establishing reference PNG
    bool approved = false;

    QJsonObject toJson() const;
    static StoryLocation fromJson(const QJsonObject &obj);
};

struct StoryOutfitLook
{
    QString lookId;            // e.g. "before", "look_1", "look_2"
    QString dayLabel;          // e.g. "Day 1 — Before", "Day 1 — Boutique Upgrade", "Day 2 — Gala Comeback"
    QString outfitDescription; // Full consistent wardrobe description for this day/phase
    QStringList productIds;    // Real featured product IDs worn in this outfit look

    QJsonObject toJson() const;
    static StoryOutfitLook fromJson(const QJsonObject &obj);
};

struct ProductionBible
{
    static QString defaultProtagonistCasting();

    QString protagonistCasting = defaultProtagonistCasting();
    QString characterDescription;
    QString characterImagePath;
    bool characterApproved = false;

    QString locationDescription;
    QString locationImagePath;
    bool locationApproved = false;

    QString beforeOutfitDescription;
    QString afterOutfitDescription;
    QString lightingStyle;
    QString continuityRules;

    // Legacy single-product fields (kept synchronized with featuredProducts.first() for backward compatibility)
    QString productId;
    QString productDisplayName;
    QString productType;
    QString productPriceText;
    QString productUrl;
    QStringList productImagePaths;

    // Multi-product selection (1 or more real user-selected products, e.g. Coat + Heels)
    QList<FeaturedProduct> featuredProducts;

    // Creative team authorization to invent supporting non-Pradize styling items (e.g. bag, jewelry, sunglasses)
    bool allowInventedSupportingItems = true;
    QList<FeaturedProduct> inventedSupportingItems;

    // Multi-character recurring cast (used for DramaBox multi-actor voiced stories;
    // empty for legacy single-protagonist stories)
    QList<StoryCharacter> cast;

    // Multi-location visual continuity bible (e.g. Plaza, Boutique, Luxury Restaurant)
    QList<StoryLocation> locations;

    // Multi-day / multi-look wardrobe progression (e.g. Day 1: Zara bag + Pradize Look 1 -> Day 2: Fresh Pradize Look 2)
    QList<StoryOutfitLook> outfitLooks;

    QList<FeaturedProduct> effectiveFeaturedProducts() const;
    QList<FeaturedProduct> allStoryProducts() const;
    FeaturedProduct findProductById(const QString &idOrName) const;
    StoryCharacter findCharacterById(const QString &idOrName) const;
    StoryLocation findLocationById(const QString &idOrName) const;
    StoryOutfitLook findOutfitLookById(const QString &idOrName) const;
    QString formatCastSummary() const;
    QString formatLocationsSummary() const;
    QString formatOutfitLooksSummary() const;
    QStringList allRealProductImagePaths() const;
    QString summaryRealProducts(const QString &separator = QStringLiteral(" + ")) const;
    QString formatInventedItemsSummary() const;
    void syncLegacyPrimaryProductFields();

    QJsonObject toJson() const;
    static ProductionBible fromJson(const QJsonObject &obj);
};

struct ShotDefect
{
    // PRODUCT_GEOMETRY_DRIFT | CHARACTER_DRIFT | END_DEFORMATION | UNNATURAL_WALKING
    // | BACKGROUND_DRIFT | FREEZE_FRAME | INCOMPLETE_ACTION | DIALOGUE_SYNC | OTHER
    QString code;
    QString severity; // CRITICAL | MAJOR | MINOR
    double startSec = 0.0;
    double endSec = 0.0;
    QString description;
    double confidence = 0.0;

    QJsonObject toJson() const;
    static ShotDefect fromJson(const QJsonObject &obj);
};

struct ShotReview
{
    int attempt = 1;
    QString status; // APPROVED | REJECTED
    int productAccuracy = 0;
    int characterConsistency = 0;
    int motionQuality = 0;
    int narrativeExecution = 0;
    QList<ShotDefect> defects;
    // APPROVE | TRIM_END | REBUILD_START_FRAME | SIMPLIFY_SHOT | RETRY_SAME | REDESIGN_SHOT | ESCALATE
    QString repairAction;
    QString repairInstruction;
    double trimToSec = 0.0;
    QString summary;
    QJsonArray subtitleCues;
    QString subtitleSource;
    QJsonObject performance;

    bool hasCriticalDefect() const;
    int averageScore() const;
    QJsonObject toJson() const;
    static ShotReview fromJson(const QJsonObject &obj);
};

struct ShotContract
{
    QJsonObject direction; // Beat, cast at frame zero, entrances and per-actor emotional continuity.
    QString shotId;            // e.g. "S01"
    QString narrativeFunction; // hook | desire_obstacle | social_conflict | discovery | upgrade_reveal | transformation | status_reversal | payoff | brand_cta
    QString sceneSummary;

    // frames_to_video | start_end_frames | ingredients_to_video | extend_previous | still_beat | website_capture
    QString generationMode = QStringLiteral("frames_to_video");
    int generationDurationSec = 4;
    double targetEditDurationSec = 4.0;
    QString aspectRatio = QStringLiteral("9:16");

    QString startFramePrompt;
    QString endFramePrompt; // Used when generationMode == "start_end_frames"
    QString videoPrompt;
    QString cameraMotion;
    QString mustPreserve;

    QString subtitleText;
    QString voiceOverLine;
    // Multi-character & spoken dialogue fields (for DramaBox voiced episodes & multi-part micro-dramas)
    int partNumber = 0;       // 0 = auto, or explicit chapter 1 / 2 / 3 for multi-part publishing
    QString locationId;       // Links to ProductionBible::locations entry for multi-location continuity
    QString outfitLookId;     // Links to ProductionBible::outfitLooks entry ("before", "look_1", "look_2", ...)
    QStringList characterIds; // Cast member IDs visible in this shot (e.g. ["heroine", "rival"])
    QString speakerId;        // Cast member ID speaking (on camera OR via speakerphone)
    QString speakerMode = QStringLiteral("on_camera"); // "on_camera" | "speakerphone" | "off_camera"
    QString spokenDialogue;   // Spoken line in dialogueLanguage (concise for crisp lip-sync)
    QString voiceDirection;   // Vocal emotion/delivery cue (e.g. "quiet steel, calm smirk")
    QString audioMood;        // tension | humiliation | resolve | upgrade | triumph (drives music score)
    bool triggerUpgradeOverlay = false;
    QString featuredProductId;   // Optional ID of specific featured product spotlighted in this shot (empty = primary/ensemble)
    QString featuredProductName; // Human-readable label of spotlighted product for UI & prompts

    QString startFramePath;
    QString endFramePath;
    bool startFrameApproved = false;
    bool endFrameApproved = false;

    // PLANNED | ASSETS_APPROVED | GENERATING | UNDER_REVIEW | APPROVED | REPAIRING | ESCALATED
    QString state = QStringLiteral("PLANNED");
    int attemptsUsed = 0;
    int maxAttempts = 3;
    int creditsUsed = 0;

    QString videoPath;
    QString trimmedVideoPath;
    QString previewWithOverlayPath;
    QString lastFrameImagePath;
    bool humanApproved = false;
    QString humanNote;
    // Batch Human Review feedback queued for this clip (applied together in one pass):
    // "" (unreviewed) | "approve" | "trim" | "regenerate"
    QString humanFeedbackAction;
    double humanTrimToSec = 0.0;
    bool humanRebuildStartFrame = false;
    bool humanRechainNextClip = false;
    int humanReplacementCount = 1; // 0 lets the director choose between one and three clips.
    QString splitOrigin; // Original shot ID shared by consecutive user-requested angles.
    QString conversationUrl;
    QString lastError;
    QJsonObject flowRecovery; // Bounded fallback stages and pending local mix, separate from creative direction.
    QList<ShotReview> reviews;

    bool isExecutableVideoMode() const;
    QString effectiveClipPath() const;
    QJsonObject toJson() const;
    static ShotContract fromJson(const QJsonObject &obj);
};

struct ColdAudienceReview
{
    bool completed = false;
    QString perceivedStory;
    QString perceivedDesire;
    QString perceivedTransformation;
    QString perceivedProduct;
    QString perceivedBrand;
    int alignmentScore = 0;
    int productClarityScore = 0;
    int brandRecallScore = 0;
    int emotionalImpactScore = 0;
    bool passed = false;
    QStringList suggestedEdits;
    QString summary;

    QJsonObject toJson() const;
    static ColdAudienceReview fromJson(const QJsonObject &obj);
};

struct StoryProductionState
{
    int schemaVersion = 1;
    QString storyId;
    QString templateId = QStringLiteral("gamer_outfit_upgrade");
    QString title;
    QString userBrief;

    QString emotionalTerritory = QStringLiteral("distinction");
    QString primaryTransformation = QStringLiteral("ordinary_to_extraordinary");
    QString secondaryTransformation = QStringLiteral("insecurity_to_confidence");
    QString narrativeMechanism = QStringLiteral("outfit_upgrade");

    bool teaserMode = false;
    int deliveryParts = 1;             // 1 = Single video, 2 = 2 Parts (Part 1 + Part 2), 3 = 3 Parts (Part 1/2/3 + Full)
    int teaserStopAfterShotIndex = -1; // -1 = auto (~30% of shots)
    bool teaserCompleted = false;
    QString seriesStarImagePath;       // Optional recurring heroine portrait reused across episodes/days
    // "batch" (default: generate all clips unattended, then review & submit feedback per clip in one pass)
    // "per_clip" (Dev/Practice: pause after each clip)
    // "auto" (unattended, no human gate)
    QString humanReviewMode = QStringLiteral("batch");
    bool humanInTheLoop = false;       // True when pausing after every clip (Dev/Practice mode)
    bool humanConfirmedAssets = false;
    bool humanConfirmedFinalVideo = false;

    QString hookText;
    QString postDescription;
    QList<QPair<QString, QString>> suggestedHooks;

    QString videoFormatLabel = QStringLiteral("vertical (9:16)");
    QString generatorId = QStringLiteral("google-flow-browser");
    QString flowModel; // Empty = Settings default, or "Omni 1.2 Flash" / "Veo 3.1 - Lite" / "Veo 3.1 - Lite [Lower Priority]"
    QString flowResolution = QStringLiteral("720p");
    bool competingWriters = false;
    bool autoSelectProductsFromCatalog = false; // Let Showrunner/Writer pick best Zara + Pradize products from curated Products list
    bool enableSubtitles = false;
    bool enableSpokenDialogue = false;
    QString dialogueLanguage = QStringLiteral("English (US)");
    bool enableVoiceOver = false;
    QString voiceOverAudioPath;
    // "none" | "dramabox_cinematic" | "luxury_tension" | "custom"
    QString musicPreset = QStringLiteral("none");
    QString musicAudioPath;

    QJsonObject storyArc; // Versioned screenplay, open questions, required beats and daily looks.
    QJsonObject assemblyRecords; // Fingerprints per delivery, invalidated by edits or missing footage.
    QJsonObject audienceReviews;
    ScriptScore scriptScore;
    ProductionBible bible;
    UpgradeOverlayComposer::UpgradeOverlaySpec upgradeOverlay;
    QList<ShotContract> shots;

    QString assembledVideoPath;
    QString teaserVideoPath;
    QString part1VideoPath;
    QString part2VideoPath;
    QString part3VideoPath;
    QString finalizedShortCode;
    QString part1ShortCode;
    QString part2ShortCode;
    QString part3ShortCode;
    QString fullShortCode;
    ColdAudienceReview finalReview;

    // Production Learning telemetry
    int totalGenerationAttempts = 0;
    int firstAttemptApprovedShots = 0;
    int totalCreditsUsed = 0;
    QMap<QString, int> defectCounts;

    int effectiveDeliveryParts() const;
    int effectiveTeaserLastShotIndex() const;
    int part1LastShotIndex() const { return effectiveTeaserLastShotIndex(); }
    int shotPartNumber(int shotIndex) const;
    QPair<int, int> shotRangeForPart(int partNumber) const; // [startIdx, endIdxExclusive)
    QString partVideoPath(int partNumber) const;
    void setPartVideoPath(int partNumber, const QString &path);
    QString partShortCode(int partNumber) const;
    void setPartShortCode(int partNumber, const QString &shortCode);
    double approvedDurationSeconds(bool teaserOnly = false) const;
    double approvedDurationSecondsForPart(int partNumber) const;
    QJsonObject toCreativeDna(const QString &shortCode,
                              const QString &accountId = {},
                              const QString &deliveryPart = QStringLiteral("full")) const;

    QJsonObject toJson() const;
    static StoryProductionState fromJson(const QJsonObject &obj);
    bool saveToFile(const QString &filePath, QString *outError = nullptr) const;
    static bool loadFromFile(const QString &filePath, StoryProductionState *outState, QString *outError = nullptr);
};

// Resolves the exact UpgradeOverlaySpec for a given shot (supporting multi-product videos where
// each shot spotlights a different real product with its own name, type, price, and thumbnail).
// Sets *outIsInventedProp = true and returns an overlay with enabled = false if the shot targets
// an invented non-Pradize supporting item (never falsely branding imagined props as Pradize).
UpgradeOverlayComposer::UpgradeOverlaySpec buildUpgradeOverlayForShot(
    const StoryProductionState &state,
    const ShotContract &shot,
    bool *outIsInventedProp = nullptr);

} // namespace Storytelling

#endif // STORYSCHEMAS_H
