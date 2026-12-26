#ifndef WORLD3DSCHEMAS_H
#define WORLD3DSCHEMAS_H

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace World3d
{

struct SocialNeedSpec
{
    QString id;
    QString label;
    QString tier;           // "Primary" | "Secondary"
    QString underlyingFear;
    QString emotionalArc;
    QString reward;
    QString genderNote;
    QString toolTip;
};

struct NarrativeMechanismSpec
{
    QString id;
    QString label;
    QString drivesEngagement;
    QString primaryNeeds;
    QString femaleAudienceAngle;
    QString toolTip;
};

struct StyleSpec
{
    QString id;             // "realistic" | "manga" | "cartoon"
    QString label;
    QString toolTip;
    QString render3dPromptHint;
    QString imageRegenPromptHint;
    QString videoPromptHint;
};

struct VoiceOption
{
    QString voiceId;        // Exact Kokoro voice key (e.g. "af_heart", "bm_george")
    QString label;          // Human-friendly label
    QString lang;           // "en-us" | "en-gb"
    QString gender;         // "female" | "male"
    QString tone;           // e.g. "warm heroine", "stern antagonist", "calm mentor"
};

struct World3dConfig
{
    QString idea;                                           // Mandatory, empty by default
    QString openingIdea = QStringLiteral(
        "Open on a confrontation already in progress. In the first line, give the protagonist a credible ultimatum. "
        "Within five seconds, make it clear what the protagonist must give up, what happens if they refuse, "
        "and why that outcome would be devastating. Make the threatened loss fit the selected main social need "
        "and use the selected narrative mechanism to shape the confrontation and the viewer's hope for a way out.\n\n"
        "Adapt the threat to the story. For example: “Sign now and you keep ten percent. Refuse and I take everything.” "
        "“Agree to the marriage tonight, or your family loses its home.” "
        "“Surrender now and I'll spare your sister. Refuse and neither of you leaves.”\n\n"
        "Show a brief reaction or have the protagonist challenge the ultimatum in their own words if that helps clarify the stakes. "
        "Give the viewer a reason to root for the protagonist and leave open how they might escape the outcome.");
    QString socialNeedId = QStringLiteral("significance");  // 1 of 6 PDF social needs
    QString narrativeMechanismId = QStringLiteral("status_reversal"); // 1 of 8 PDF mechanisms
    int targetDurationSec = 300;                            // 5 min default (minimum 300s)
    int totalParts = 1;                                     // Multi-part split (e.g. 9 min / 3 parts: generate Part 1 first)
    int numberOfBegins = 1;                                 // Alternate opening variants (1 = single opening)
    int minSecBegin = 10;                                   // Active when numberOfBegins > 1; complete scenes totaling > minSecBegin

    // Clip-type target proportions (must sum to 100)
    int dialoguePct = 55;           // 2-5s: Advance conflict; alternate speaker and listener
    int silentEmotionPct = 25;      // 3-6s: Reveal an emotional change without words
    int environmentDetailPct = 15;  // 1-3s: Establish place, shoes and context
    int otherActionPct = 5;         // 2-5s: Show a decision or meaningful movement

    // CLI selections (persisted by display name)
    QString scriptCliName;
    QString sceneBreakdownCliName;
    QString reviewCliName;
    QString threeDGenCliName;
    QString imageRegenCliName;
    QString qaCliName;
    // Permissive fallback CLI used on policy/safety blocks (images & video) after
    // primary attempts fail, before giving up (defaults to Grok; empty = disabled).
    QString policyFallbackCliName = QStringLiteral("Grok");

    // Video backends to alternate (multi-check: e.g. Gemini + Google Flow)
    QStringList videoGeneratorIds;
    // Preferred video generator for facial-expression ('silent_emotion') clips
    // (defaults to Grok CLI; automatically skipped if quota/limits are exhausted).
    QString preferredFaceVideoGeneratorId = QStringLiteral("grok-cli");

    // Rendering / pipeline modes
    bool threeDOnly = false;
    bool humanValidate3dFirst = true;
    bool addSubtitles = true;                               // Burn timed TikTok-style dialogue subtitles (checked by default)
    QString styleId = QStringLiteral("realistic");          // "realistic" | "manga" | "cartoon"
    bool fashionUpgradeEnabled = false;
    QStringList selectedProductIds;                         // Optional Pradize catalog products
    bool showPradizePrice = false;
    QString pradizeDomain = QStringLiteral("pradize.com");

    // Retry & escalation budgets
    int imageRetryLimit = 2;
    int videoRetryLimit = 3;
    int policyFallbackAfterAttempts = 2;                    // Trigger permissive fallback CLI after X failed primary attempts
    int totalRetryAfterTweakLimit = 15;

    // Non-Realistic styles are always locked to 3D generation only.
    bool effectiveThreeDOnly() const
    {
        return threeDOnly || styleId.trimmed().toLower() != QLatin1String("realistic");
    }

    // Safety convergence caps for review/improve loops (Steps 2 & 4)
    int maxScriptReviewRounds = 5;
    int maxSceneReviewRounds = 4;

    QJsonObject toJson() const;
    static World3dConfig fromJson(const QJsonObject &obj);
};

struct World3dCharacter
{
    QString id;             // Stable snake_case ID, e.g. "claire"
    QString name;
    QString role;           // "heroine" | "antagonist" | "mentor" | "supporting"
    QString gender;         // "female" | "male"
    QString ageGroup;       // "young" | "adult" | "senior"
    QString appearance;     // Face, hair, build, posture
    QString baseOutfit;     // Initial outfit & shoes
    QStringList outfitStates; // Outfit variants (for fashion upgrade tracking)

    // Locked local Kokoro voice (guarantees 100% character voice consistency)
    QString voiceId;        // e.g. "af_heart"
    QString voiceLang = QStringLiteral("en-us");
    double voicePitch = 1.0;
    double voiceSpeed = 1.0;

    // 3D appearance palette hints
    QString primaryColorHex = QStringLiteral("#3b4a6b");
    QString accentColorHex = QStringLiteral("#c8a96a");
    double heightMeters = 1.68;

    QJsonObject toJson() const;
    static World3dCharacter fromJson(const QJsonObject &obj);
};

struct World3dLocation
{
    QString id;             // Stable snake_case ID, e.g. "atelier_lobby"
    QString name;
    QString description;    // Architectural details, textures, props
    QString lightingMood;   // e.g. "warm golden hour", "cool fluorescent tension"
    QString floorColorHex = QStringLiteral("#2f2a27");
    QString wallColorHex = QStringLiteral("#d8d1c5");
    QStringList keyProps;

    QJsonObject toJson() const;
    static World3dLocation fromJson(const QJsonObject &obj);
};

struct World3dScene
{
    QString sceneId;        // e.g. "scene_01"
    int orderIndex = 0;
    int partNumber = 1;     // 1..config.totalParts (Part 1 generated first when totalParts > 1)
    // "dialogue" | "silent_emotion" | "env_product" | "other_action"
    QString clipType = QStringLiteral("dialogue");
    double targetDurationSec = 4.0;
    double actualDurationSec = 0.0;

    QString locationId;
    QStringList characterIds;
    bool hasPeople = true;
    QString speakerId;      // Empty for silent scenes
    QString listenerId;     // Alternates speaker & listener in dialogue scenes
    QString dialogueText;   // Exact spoken line(s) for this scene
    QString emotionalBeat;  // Mood / emotional shift
    QString mood = QStringLiteral("tension"); // "tension"|"humiliation"|"resolve"|"upgrade"|"triumph"

    // Simple visual & camera specification (no complex combat/fighting)
    QString cameraShot;     // e.g. "medium close-up", "slow push-in", "low angle shoe detail"
    QString actionSummary;  // Simple grounded physical action
    QString visualDescription;
    QString videoPrompt;    // Derived/tweakable prompt for Step 7 video generation
    QString stylePromptNotes;

    // Optional Fashion Upgrade (Step 5) metadata
    bool isFashionUpgrade = false;
    bool heroineOutfitChangesHere = false;
    QString outfitStateAfter;
    QString productId;
    QString productName;
    QString productType;
    QString productPriceText;
    QString productImagePath;

    // Step 6: Locked audio & 3D render artifacts
    QString voiceAudioPath;
    double voiceDurationSec = 0.0;
    QString startFrame3dPath;
    QString endFrame3dPath;
    QString rendered3dClipPath;
    QString voiced3dClipPath;
    QString renderRevision;

    // Step 7: Styled frames & video generation artifacts (when !threeDOnly && hasPeople)
    QString styledStartImagePath;
    QString styledEndImagePath;
    QString rawVideoClipPath;
    QString finalClipPath;
    QString usedVideoGeneratorId;

    // Status, QA, escalation & human feedback
    // "PENDING" | "AUDIO_READY" | "3D_READY" | "NEEDS_REVIEW" | "APPROVED" | "FAILED"
    QString state = QStringLiteral("PENDING");
    int imageAttemptsUsed = 0;
    int videoAttemptsUsed = 0;
    int currentPromptAttempts = 0;
    int escalationTier = 0; // 0 = base, 1 = text tweak, 2 = image regen, 3 = scene redesign
    QString qaVerdict;      // "PASS" | "TRIM_END" | "RETRY"
    QString qaNotes;
    QString lastError;
    QString humanFeedback;
    bool queuedForFix = false;
    double trimToSec = 0.0;

    QJsonObject toJson() const;
    static World3dScene fromJson(const QJsonObject &obj);
};

struct World3dReviewRound
{
    QString stage;          // "script_review" | "scene_review"
    int roundNumber = 1;
    bool done = false;
    QString summary;
    QString critique;

    QJsonObject toJson() const;
    static World3dReviewRound fromJson(const QJsonObject &obj);
};

enum class OpeningDecision { Pending, Approved, Rejected };

struct World3dBeginVariant
{
    int variantIndex = 1;           // 1-based: Begin 1, Begin 2, Begin 3...
    QString label;                  // e.g. "Begin 1 (Original)" / "Begin 2 (Cold Open)"
    QString hookAngle;              // Varied script/camera/action angle (consistent faces & background)
    QList<World3dScene> scenes;     // Complete small scenes whose combined duration is strictly > minSecBegin
    QString preview3dPath;
    QString assembledPath;
    OpeningDecision decision = OpeningDecision::Pending;

    double totalDurationSec() const;
    QJsonObject toJson() const;
    static World3dBeginVariant fromJson(const QJsonObject &obj);
};

struct ClipProportions
{
    double totalDurationSec = 0.0;
    double dialogueSec = 0.0;
    double silentEmotionSec = 0.0;
    double environmentDetailSec = 0.0;
    double otherActionSec = 0.0;

    double dialoguePct() const;
    double silentEmotionPct() const;
    double environmentDetailPct() const;
    double otherActionPct() const;
};

struct World3dProductionState
{
    int schemaVersion = 1;
    QString productionId;
    QString title;
    QString hookText;
    QString postDescription;
    QString createdAt;
    QString updatedAt;

    World3dConfig config;

    // Stage tracking ("IDLE" | "SCRIPT" | "SCRIPT_REVIEW" | "SCENES" | "SCENE_REVIEW"
    //                 | "FASHION_UPGRADE" | "RENDER_3D" | "REGEN_VIDEO" | "ASSEMBLED" | "FINALIZED")
    QString stage = QStringLiteral("IDLE");

    // Step 1 & 2 artifacts
    QString initialScript;
    QString refinedScript;
    QList<World3dReviewRound> scriptReviewHistory;

    // Step 3, 4 & 5 artifacts
    QList<World3dCharacter> characters;
    QList<World3dLocation> locations;
    QList<World3dScene> scenes;
    int completedScriptBlockCount = 0; // Resumable progress through chunked Step 3b scene breakdown
    QList<World3dReviewRound> sceneReviewHistory;
    QJsonObject world3dSceneSpec; // Persistent stage, cast and lighting

    // Multi-begin opening variants & first-5-second hook optimization
    bool openingHooksOptimized = false;
    int openingPrefixSceneCount = 0;
    QList<World3dBeginVariant> beginVariants;
    int selectedBeginIndex = 0;
    int activeBeginIndex() const;

    // Step 6, 7, 8 & 9 tracking (per-part outputs when config.totalParts > 1)
    int totalTweaksUsed = 0;      // Counts +1 each time a full videoRetryLimit cycle fails and escalates
    QString musicBedPath;
    QString preview3dVideoPath;
    QString assembledVideoPath;
    QString finalizedShortCode;
    QMap<int, QString> partPreview3dPaths;
    QMap<int, QString> previewRevisions;
    QMap<int, QString> approved3dRevisions;
    QMap<int, QString> partAssembledVideoPaths;
    QMap<int, QString> partFinalizedShortCodes;

    QJsonObject toJson() const;
    static World3dProductionState fromJson(const QJsonObject &obj);
    bool saveToFile(const QString &filePath) const;
    static bool loadFromFile(const QString &filePath, World3dProductionState *outState);

    QJsonObject toCreativeDna(const QString &shortCode,
                              const QString &deliveryPart = QStringLiteral("full")) const;
    const World3dCharacter *findCharacter(const QString &id) const;
    const World3dLocation *findLocation(const QString &id) const;
    QList<int> sceneIndicesForPart(int partNumber) const;
    bool isPartRendered(int partNumber) const;
};

// Catalogs (populated from Storytelling_Theory_Study_Sheet.pdf and Kokoro voice inventory)
const QList<SocialNeedSpec> &socialNeeds();
const SocialNeedSpec &socialNeedById(const QString &id);

const QList<NarrativeMechanismSpec> &narrativeMechanisms();
const NarrativeMechanismSpec &narrativeMechanismById(const QString &id);

const QList<StyleSpec> &styles();
const StyleSpec &styleById(const QString &id);

const QList<VoiceOption> &voiceOptions();
const VoiceOption &voiceOptionById(const QString &voiceId);

// Assigns unique locked Kokoro voices to every character that doesn't already have one.
void assignLockedCharacterVoices(QList<World3dCharacter> &characters);

// Clip-type helpers
QString normalizeClipType(const QString &raw);
QString clipTypeDisplayLabel(const QString &clipType);
void clipTypeDurationBounds(const QString &clipType, double *outMinSec, double *outMaxSec);

// Deterministic validators & multi-begin / multi-part helpers
QStringList validateConfig(const World3dConfig &config);
QString validateSimpleAction(const QString &actionText);
ClipProportions computeClipProportions(const QList<World3dScene> &scenes);
QStringList validateScenePlan(const World3dProductionState &state, double proportionTolerancePct = 12.0);
// Validates that the first 5 seconds of an opening sequence are structurally scroll-stopping
// (human presence on Shot 1, snappy <=3.5s opening beat, >=2 distinct shots in 0-5s, simple grounded actions).
QStringList validateOpeningFirst5Sec(const QList<World3dScene> &scenes);
// Counts the leading complete Part-1 scenes whose sum is strictly > minSecBegin (never splits a scene).
int computeOpeningPrefixCount(const QList<World3dScene> &scenes, int minSecBegin);
// Splits spoken dialogue into balanced subtitle chunks without breaking on honorific periods (Mr., Mrs., Dr., etc.).
QStringList splitSubtitleChunks(const QString &dialogueText);
// Ensures every scene has a valid partNumber in [1..totalParts] with balanced coverage across parts.
void ensurePartAssignments(QList<World3dScene> &scenes, int totalParts);

} // namespace World3d

#endif // WORLD3DSCHEMAS_H
