#include "InspirationAdaptationMethod.h"

#include "AbstractCli.h"

#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>
#include <algorithm>

namespace
{
QMap<QString, const InspirationAdaptationMethod *> &registry()
{
    static QMap<QString, const InspirationAdaptationMethod *> entries;
    return entries;
}

QString ensureVideoPrefix(const QString &raw)
{
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
    {
        return QString{};
    }
    if (trimmed.startsWith(QLatin1String("Generate a video:"), Qt::CaseInsensitive))
    {
        return trimmed;
    }
    return QStringLiteral("Generate a video: ") + trimmed;
}

QString ensureTrailingPeriod(const QString &raw)
{
    const QString t = raw.trimmed();
    if (t.isEmpty())
    {
        return t;
    }
    if (t.endsWith(QLatin1Char('.')) || t.endsWith(QLatin1Char('!')) || t.endsWith(QLatin1Char('?')))
    {
        return t;
    }
    return t + QLatin1Char('.');
}

// Method 1 ("reference_swap"):
// Skips scene Properties completely.
// Step 1: Cleanly removes text/UI/artifacts from the reference image and replaces ONLY the product
//         with our exact real product (preserving exact pose, framing, outfit, setting, and lighting).
// Step 2: Animates that exact regenerated image with a concise, pure-motion prompt (zero conflicting
//         scene/model/outfit overrides).
class DirectSwapAnimateMethod final : public InspirationAdaptationMethod
{
public:
    QString id() const override
    {
        return QStringLiteral("reference_swap");
    }

    QString name() const override
    {
        return QStringLiteral("Direct Swap + Pure Motion (No Scene Properties)");
    }

    QString description() const override
    {
        return QStringLiteral(
            "Skips scene A/B properties: cleans text/artifacts and swaps our product into the "
            "inspiration frame, then animates that exact image with a short motion-only prompt.");
    }

    int sortOrder() const override
    {
        return 10;
    }

    bool requiresReferenceMedia() const override
    {
        return true;
    }

    bool usesSceneProperties() const override
    {
        return false;
    }

    bool appendsPropertiesToVideoPrompt() const override
    {
        return false;
    }

    QString plannerSlotInstruction(const PromptContext &ctx) const override
    {
        return QStringLiteral(
            "STRICT PRODUCT SWAP + PURE MOTION (NO SCENE OVERRIDES): Step 1 will preserve the exact "
            "scene, subject count, outfit, lighting, and camera framing of %1 while swapping in our "
            "product. For format=video, write a SHORT, SIMPLE 1-2 sentence motion-only \"prompt\" "
            "(25-40 words max, starting with \"Generate a video: \") that ONLY describes smooth "
            "natural movement starting from the regenerated image (matching the reference motion if "
            "multiple reference frames exist, or subtle ankle/weight shift + gentle camera glide if "
            "single frame) while keeping the exact scene, subject, outfit, and shoes unchanged.")
            .arg(ctx.referenceFrames.isEmpty()
                     ? QStringLiteral("the reference scene")
                     : ctx.referenceFrames.join(QStringLiteral(", ")));
    }

    QString buildVideoStartingFramePrompt(const PromptContext &ctx) const override
    {
        const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
        QString prompt = marker + QStringLiteral(
            "You are given TWO image files in the current working directory:\n"
            "1. '%1' — the REFERENCE SCENE (captured from a social-media inspiration post). "
            "Use this for the exact scene composition, environment/background, lighting, camera "
            "angle, framing, model pose, and outfit styling.\n"
            "2. '%2' — OUR REAL PRODUCT%3. This is the EXACT product that must appear in the "
            "generated image.\n\n"
            "Generate a NEW high-quality starting frame for a %4 social-media video by "
            "REPLACING the featured shoes/product in '%1' with OUR REAL PRODUCT from '%2':\n"
            "- Scene & composition: preserve the exact setting, subject count, camera angle, framing, "
            "lighting, mood, model pose, and outfit styling from '%1', adapted cleanly to a full %4 "
            "canvas (no letterboxing, pillarboxing, or blank bars).\n"
            "- Product replacement (NON-NEGOTIABLE): completely remove the original shoes/product "
            "shown in '%1' and replace them with the EXACT product from '%2' — matching its exact "
            "silhouette, heel shape and height, straps/closures, print/pattern, color, material, "
            "and hardware details. Do NOT blend features of the reference product with our product.\n"
            "- Clean starting frame for video animation: remove all social network icons, UI "
            "overlays, watermarks, captions, logos, and text.\n")
            .arg(ctx.referenceSceneFile,
                 ctx.productImageFile,
                 ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary),
                 ctx.videoFormatLabel);
        if (!ctx.seasonalGuidance.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Seasonal & weather coherence: %1\n").arg(ctx.seasonalGuidance.trimmed());
        }
        if (!ctx.productSummary.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Product-occasion & silhouette match: %1\n")
                          .arg(productStylingCoherenceInstruction(ctx.productSummary));
        }
        if (!ctx.adaptationNotes.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Adaptation notes: %1\n").arg(ctx.adaptationNotes.trimmed());
        }
        if (!ctx.refinementFixNote.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Specific refinement adjustment: %1\n").arg(ctx.refinementFixNote.trimmed());
        }
        prompt += QStringLiteral(
            "Save the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(ctx.outputImageFile);
        return prompt;
    }

    QString finalizeVideoAnimationPrompt(const QString &plannedPrompt,
                                         const PromptContext &ctx) const override
    {
        if (!plannedPrompt.trimmed().isEmpty())
        {
            return ensureTrailingPeriod(ensureVideoPrefix(plannedPrompt));
        }
        const bool fromMultiFrameVideo = ctx.referenceFrames.size() >= 2;
        return fromMultiFrameVideo
            ? QStringLiteral(
                  "Generate a video: Smoothly animate this exact starting image with fluid, natural "
                  "movement matching the reference pacing, keeping the exact scene, subject, outfit, "
                  "lighting, and %1 unchanged with no cuts and no on-screen text.")
                  .arg(ctx.productSummary.isEmpty() ? QStringLiteral("shoes") : ctx.productSummary)
            : QStringLiteral(
                  "Generate a video: Smoothly animate this exact starting image with subtle, natural "
                  "motion — a gentle ankle turn and poised weight shift catching the light on the %1 "
                  "with a slow, steady camera glide — keeping the exact scene, subject, outfit, and "
                  "shoes unchanged with no cuts and no text.")
                  .arg(ctx.productSummary.isEmpty() ? QStringLiteral("heels") : ctx.productSummary);
    }

    QString buildStillOrCarouselPrompt(const QString &plannedPrompt,
                                       const PromptContext &ctx,
                                       bool *outAttachReferenceScene) const override
    {
        if (outAttachReferenceScene)
        {
            *outAttachReferenceScene = !ctx.referenceSceneFile.isEmpty();
        }
        QString out = QStringLiteral(
            "Recreate the exact scene composition, pose, lighting, and setting of '%1' (removing any "
            "text or UI icons), completely replacing its featured product with our exact real product "
            "shown in '%2' (%3). %4")
            .arg(ctx.referenceSceneFile, ctx.productImageFile, ctx.productSummary, plannedPrompt.trimmed());
        if (!ctx.seasonalGuidance.trimmed().isEmpty())
        {
            out += QStringLiteral(" ") + ensureTrailingPeriod(ctx.seasonalGuidance);
        }
        return out.trimmed();
    }
};

// Method 2 ("reference_variant"):
// Uses scene Properties ONLY in Step 1 (when regenerating the starting image from the reference +
// product), then animates that regenerated image with a short pure-motion prompt in Step 2 so the
// video prompt never contradicts the starting image.
class VariantInImageThenAnimateMethod final : public InspirationAdaptationMethod
{
public:
    QString id() const override
    {
        return QStringLiteral("reference_variant");
    }

    QString name() const override
    {
        return QStringLiteral("Image Variant + Pure Motion (Properties in Step 1 Only)");
    }

    QString description() const override
    {
        return QStringLiteral(
            "Applies A/B scene/lighting/styling tweaks during Step 1 image regeneration while keeping "
            "the inspiration's hook pose & camera angle, then animates that image with a simple motion prompt.");
    }

    int sortOrder() const override
    {
        return 20;
    }

    bool requiresReferenceMedia() const override
    {
        return true;
    }

    bool usesSceneProperties() const override
    {
        return true;
    }

    bool appendsPropertiesToVideoPrompt() const override
    {
        return false;
    }

    QString plannerSlotInstruction(const PromptContext &ctx) const override
    {
        Q_UNUSED(ctx);
        return QStringLiteral(
            "IMAGE VARIANT IN STEP 1 + PURE MOTION IN STEP 2: Step 1 will combine the inspiration's "
            "camera angle/pose with the slot's A/B properties to generate the starting image (baking any "
            "model/hair/wardrobe/setting changes directly into the image). For format=video, write a "
            "SHORT, SIMPLE 1-2 sentence motion-only \"prompt\" (25-45 words max, starting with "
            "\"Generate a video: \") that animates the regenerated starting image smoothly — NEVER ask "
            "the video model to change or morph the model's hair, identity, or outfit mid-video.");
    }

    QString buildVideoStartingFramePrompt(const PromptContext &ctx) const override
    {
        const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
        QString prompt = marker + QStringLiteral(
            "You are given TWO image files in the current working directory:\n"
            "1. '%1' — the REFERENCE SCENE (captured from a winning social-media inspiration post).\n"
            "2. '%2' — OUR REAL PRODUCT%3. This is the EXACT product that must appear in the generated image.\n\n"
            "Generate a NEW high-quality starting frame for a %4 social-media video by keeping the core "
            "winning visual hook of '%1' while introducing a tasteful sibling variation:\n"
            "- Keep from '%1': the flattering camera angle, leg/body framing, pose energy, and prominent "
            "visual focus on the featured product.\n"
            "- Controlled variation (bake 100% into this starting frame): refresh the backdrop/setting, "
            "lighting mood, model appearance/hair, or outfit styling so this feels like a distinct "
            "sibling creative%5. If any model/hair/wardrobe/setting change is requested, apply it "
            "COMPLETELY in this image so zero conflicting traits from '%1' or '%2' remain.\n"
            "- Product accuracy (NON-NEGOTIABLE): completely replace the reference shoes/product with "
            "OUR EXACT REAL PRODUCT from '%2' — matching its exact silhouette, heel shape/height, straps, "
            "print/pattern, color, material, and hardware.\n"
            "- Clean starting frame for video animation: full %4 canvas, zero social UI icons, watermarks, "
            "logos, or overlaid text.\n")
            .arg(ctx.referenceSceneFile,
                 ctx.productImageFile,
                 ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary),
                 ctx.videoFormatLabel,
                 ctx.propertyFragments.trimmed().isEmpty()
                     ? QString{}
                     : QStringLiteral(" guided by: %1").arg(ctx.propertyFragments.trimmed()));
        if (!ctx.seasonalGuidance.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Seasonal & weather coherence: %1\n").arg(ctx.seasonalGuidance.trimmed());
        }
        if (!ctx.productSummary.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Product-occasion & silhouette match: %1\n")
                          .arg(productStylingCoherenceInstruction(ctx.productSummary));
        }
        if (!ctx.adaptationNotes.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Adaptation notes: %1\n").arg(ctx.adaptationNotes.trimmed());
        }
        if (!ctx.refinementFixNote.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Specific refinement adjustment: %1\n").arg(ctx.refinementFixNote.trimmed());
        }
        prompt += QStringLiteral(
            "Save the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(ctx.outputImageFile);
        return prompt;
    }

    QString finalizeVideoAnimationPrompt(const QString &plannedPrompt,
                                         const PromptContext &ctx) const override
    {
        if (!plannedPrompt.trimmed().isEmpty())
        {
            return ensureTrailingPeriod(ensureVideoPrefix(plannedPrompt));
        }
        return QStringLiteral(
            "Generate a video: Smoothly animate this exact starting image with fluid, natural "
            "movement and a steady editorial camera glide showcasing %1, keeping the scene, styling, "
            "and exact product design consistent throughout with no cuts and no text.")
            .arg(ctx.productSummary.isEmpty() ? QStringLiteral("the featured heels") : ctx.productSummary);
    }

    QString buildStillOrCarouselPrompt(const QString &plannedPrompt,
                                       const PromptContext &ctx,
                                       bool *outAttachReferenceScene) const override
    {
        if (outAttachReferenceScene)
        {
            *outAttachReferenceScene = !ctx.referenceSceneFile.isEmpty();
        }
        QString out = QStringLiteral(
            "Keep the winning camera angle, leg/body framing, and visual hook energy of '%1', "
            "introduce a fresh complementary backdrop/lighting/outfit variation, and completely "
            "replace the featured product with our exact real product shown in '%2' (%3). %4")
            .arg(ctx.referenceSceneFile, ctx.productImageFile, ctx.productSummary, plannedPrompt.trimmed());
        if (!ctx.propertyFragments.trimmed().isEmpty())
        {
            out += QStringLiteral(" ") + ensureTrailingPeriod(ctx.propertyFragments);
        }
        if (!ctx.seasonalGuidance.trimmed().isEmpty())
        {
            out += QStringLiteral(" ") + ensureTrailingPeriod(ctx.seasonalGuidance);
        }
        return out;
    }
};

// Method 3 ("reference_properties_full"):
// Full Properties-driven scene & motion (inspired by the reference's hook concept, while both Step 1
// and Step 2 explicitly apply all sampled A/B Properties from the Properties tree so Step 1 and
// Step 2 agree 100% on the scene, model count, lighting, and styling).
class PropertiesGuidedFullMethod final : public InspirationAdaptationMethod
{
public:
    QString id() const override
    {
        return QStringLiteral("reference_properties_full");
    }

    QString name() const override
    {
        return QStringLiteral("Full A/B Properties Scene + Motion");
    }

    QString description() const override
    {
        return QStringLiteral(
            "Builds both the starting frame and the video animation prompt directly from the "
            "sampled A/B Properties tree (inspired by the reference's pacing/hook).");
    }

    int sortOrder() const override
    {
        return 30;
    }

    bool requiresReferenceMedia() const override
    {
        return true;
    }

    bool usesSceneProperties() const override
    {
        return true;
    }

    bool appendsPropertiesToVideoPrompt() const override
    {
        return true;
    }

    QString plannerSlotInstruction(const PromptContext &ctx) const override
    {
        Q_UNUSED(ctx);
        return QStringLiteral(
            "FULL A/B PROPERTIES SCENE + MOTION: Build a cohesive scene and smooth camera/model "
            "motion matching ALL listed A/B properties below, inspired by the reference's hook energy. "
            "Step 1 already bakes the target model/hair/wardrobe/setting into the starting image — keep "
            "that exact subject and outfit consistent from frame 0 to the end without morphing mid-clip.");
    }

    QString buildVideoStartingFramePrompt(const PromptContext &ctx) const override
    {
        const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
        QString prompt = marker + QStringLiteral(
            "You are given '%1' — OUR REAL PRODUCT%2 — in the current working directory.\n"
            "Generate a brand-new, scroll-stopping %3 fashion-editorial starting frame for a social-media "
            "video that follows EVERY ONE of these scene & styling specifications%4:\n"
            "- Product accuracy (NON-NEGOTIABLE): extract ONLY the product design from '%1' and feature "
            "our exact product prominently (matching its exact silhouette, heel shape/height, straps, "
            "print/pattern, color, material). Completely replace any original model, legs, wardrobe, or "
            "studio backdrop that may appear in '%1' with the new scene and subject specified here.\n"
            "- Clean starting frame: full %3 canvas, zero watermarks, social icons, or text.\n")
            .arg(ctx.productImageFile,
                 ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary),
                 ctx.videoFormatLabel,
                 ctx.propertyFragments.trimmed().isEmpty()
                     ? QString{}
                     : QStringLiteral(":\n- Scene & A/B properties (bake 100% into this image): %1")
                           .arg(ctx.propertyFragments.trimmed()));
        if (!ctx.seasonalGuidance.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Seasonal & weather coherence: %1\n").arg(ctx.seasonalGuidance.trimmed());
        }
        if (!ctx.productSummary.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Product-occasion & silhouette match: %1\n")
                          .arg(productStylingCoherenceInstruction(ctx.productSummary));
        }
        if (!ctx.adaptationNotes.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Adaptation notes: %1\n").arg(ctx.adaptationNotes.trimmed());
        }
        if (!ctx.refinementFixNote.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Specific refinement adjustment: %1\n").arg(ctx.refinementFixNote.trimmed());
        }
        prompt += QStringLiteral(
            "Save the result in the current working directory as exactly '%1'.\n"
            "Do not modify the original file. Reply with just the output file name.")
            .arg(ctx.outputImageFile);
        return prompt;
    }

    QString finalizeVideoAnimationPrompt(const QString &plannedPrompt,
                                         const PromptContext &ctx) const override
    {
        QString base = plannedPrompt.trimmed().isEmpty()
            ? QStringLiteral("Generate a video: Smoothly animate the starting image with confident "
                             "editorial motion showcasing %1")
                  .arg(ctx.productSummary.isEmpty() ? QStringLiteral("our product") : ctx.productSummary)
            : ensureVideoPrefix(plannedPrompt);
        base = ensureTrailingPeriod(base);
        if (!ctx.propertyFragments.trimmed().isEmpty())
        {
            base += QStringLiteral(" ") + ensureTrailingPeriod(ctx.propertyFragments);
        }
        return base;
    }

    QString buildStillOrCarouselPrompt(const QString &plannedPrompt,
                                       const PromptContext &ctx,
                                       bool *outAttachReferenceScene) const override
    {
        if (outAttachReferenceScene)
        {
            *outAttachReferenceScene = false;
        }
        QString out = ensureTrailingPeriod(plannedPrompt);
        if (!ctx.propertyFragments.trimmed().isEmpty())
        {
            out += QStringLiteral(" ") + ensureTrailingPeriod(ctx.propertyFragments);
        }
        if (!ctx.seasonalGuidance.trimmed().isEmpty())
        {
            out += QStringLiteral(" ") + ensureTrailingPeriod(ctx.seasonalGuidance);
        }
        return out.trimmed();
    }
};

// Method 4 ("editorial_ab"):
// Used when no reference media exists (e.g., URL-only reference or 0 approved references yet).
class EditorialPropertiesOnlyMethod final : public InspirationAdaptationMethod
{
public:
    QString id() const override
    {
        return QStringLiteral("editorial_ab");
    }

    QString name() const override
    {
        return QStringLiteral("Pure Product + A/B Properties (No Reference Media)");
    }

    QString description() const override
    {
        return QStringLiteral(
            "Generates a fresh product-centric scene and animation guided by the A/B Properties tree.");
    }

    int sortOrder() const override
    {
        return 90;
    }

    bool requiresReferenceMedia() const override
    {
        return false;
    }

    bool usesSceneProperties() const override
    {
        return true;
    }

    bool appendsPropertiesToVideoPrompt() const override
    {
        return true;
    }

    QString plannerSlotInstruction(const PromptContext &ctx) const override
    {
        Q_UNUSED(ctx);
        return QStringLiteral(
            "PURE EDITORIAL A/B (FIRST-FRAME LOCKED): Step 1 bakes the complete fashion-editorial scene "
            "and ALL listed A/B properties into exact Frame 0. For format=video, write a concise motion-first "
            "prompt that begins natural movement IMMEDIATELY on frame 1 from that exact framing/pose — never "
            "describe a different opening camera shot or ask for an opening cut.");
    }

    QString buildVideoStartingFramePrompt(const PromptContext &ctx) const override
    {
        return PropertiesGuidedFullMethod{}.buildVideoStartingFramePrompt(ctx);
    }

    QString finalizeVideoAnimationPrompt(const QString &plannedPrompt,
                                         const PromptContext &ctx) const override
    {
        return PropertiesGuidedFullMethod{}.finalizeVideoAnimationPrompt(plannedPrompt, ctx);
    }

    QString buildStillOrCarouselPrompt(const QString &plannedPrompt,
                                       const PromptContext &ctx,
                                       bool *outAttachReferenceScene) const override
    {
        return PropertiesGuidedFullMethod{}.buildStillOrCarouselPrompt(
            plannedPrompt, ctx, outAttachReferenceScene);
    }
};

// Method 5 ("two_step_reveal"):
// Works both WITH Research inspirations and WITHOUT reference media (using A/B Properties):
// - Step 0 (Image CLI): Regenerates a clean neck-down (collarbone-to-shoes, faceless) 9:16 editorial
//   starting frame that bakes in the complete target outfit, model styling, lighting, setting, and
//   exact catalog product (avoiding Veo's real-person face filter AND eliminating any 1-2s flash of
//   an un-updated model).
// - Step 1 Video (~10s, fresh Gemini chat kept open): Slow-motion close-up camera reveal rising
//   smoothly from the shoes/heels at the bottom up to the collarbone/neck.
// - Step 2 Video (~10s continuation in the same Gemini chat, 0 uploaded images): Dynamic multi-camera
//   cuts alternating between crisp shoe close-ups in motion and full-body shots of the model in full.
class TwoStepRevealMethod final : public InspirationAdaptationMethod
{
public:
    QString id() const override
    {
        return QStringLiteral("two_step_reveal");
    }

    QString name() const override
    {
        return QStringLiteral("2-Step Reveal: Slow-Mo Bottom-to-Top + Multi-Angle Full Look");
    }

    QString description() const override
    {
        return QStringLiteral(
            "2-step multi-video sequence: (1) slow-motion close-up reveal rising from the product at "
            "the bottom up to the neck, followed in the same Gemini conversation by (2) dynamic "
            "camera cuts alternating crisp close-ups and the model in full.");
    }

    int sortOrder() const override
    {
        return 95;
    }

    bool requiresReferenceMedia() const override
    {
        return false;
    }

    bool supportsReferenceMedia() const override
    {
        return true;
    }

    bool supportsWithoutReferenceMedia() const override
    {
        return true;
    }

    bool usesSceneProperties() const override
    {
        return true;
    }

    bool appendsPropertiesToVideoPrompt() const override
    {
        return false;
    }

    bool isTwoStepVideoStrategy() const override
    {
        return true;
    }

    QString plannerSlotInstruction(const PromptContext &ctx) const override
    {
        Q_UNUSED(ctx);
        return QStringLiteral(
            "TWO-STEP MULTI-VIDEO REVEAL (Step 1 Slow-Mo Bottom-to-Top Close-Up -> Step 2 Alternating "
            "Close-Up & Full-Body Views): Step 0 regenerates a neck-down (collarbone-to-shoes, no face) "
            "starting frame baking in all A/B properties, outfit, and our exact product. Write BOTH:\n"
            "    * \"prompt\" (Step 1 video, ~10s): starting with \"Generate a video: \", describe a "
            "slow-motion close-up bottom-to-top camera reveal of the woman walking gracefully forward, "
            "starting tightly framed on the shoes/feet at the bottom and gliding smoothly upward along "
            "the legs and outfit up to the collarbone/neck (never morphing model/outfit mid-clip).\n"
            "    * \"step2Prompt\" (Step 2 continuation in same chat, ~10s): starting with "
            "\"Generate a video: In the next video, \", describe 3 dynamic alternating camera views of "
            "her walking — alternating between crisp low-angle close-ups of the shoes in motion and "
            "full-body head-to-toe shots of the stylish model in full outfit and heels, keeping the "
            "exact same shoes, outfit, lighting, and setting.");
    }

    QString buildVideoStartingFramePrompt(const PromptContext &ctx) const override
    {
        const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
        const QString prodLabel = ctx.productSummary.isEmpty()
            ? QString{}
            : QStringLiteral(" (%1)").arg(ctx.productSummary);
        QString prompt = marker;
        if (!ctx.referenceSceneFile.isEmpty())
        {
            prompt += QStringLiteral(
                "You are given TWO image files in the current working directory:\n"
                "1. '%1' — the REFERENCE SCENE (use for luxury mood, floor/runway vibe, and styling energy).\n"
                "2. '%2' — OUR REAL PRODUCT%3. This is the EXACT product that must appear on the model's feet.\n\n")
                .arg(ctx.referenceSceneFile, ctx.productImageFile, prodLabel);
        }
        else
        {
            prompt += QStringLiteral(
                "You are given '%1' — OUR REAL PRODUCT%2 — in the current working directory.\n\n")
                .arg(ctx.productImageFile, prodLabel);
        }

        prompt += QStringLiteral(
            "Generate a brand-new, scroll-stopping %1 fashion-editorial starting frame for a 2-step "
            "reveal video:\n"
            "- Framing & refusal-safe composition (CRITICAL): frame the stylish woman walking forward "
            "from COLLARBONE / NECK DOWN TO HER SHOES (neck-to-toe framing — NO face or head visible in "
            "this starting image) so both the complete outfit silhouette AND the featured shoes at the "
            "bottom are clearly established for video continuation.\n"
            "- Bake ALL subject & scene updates into this image: completely generate a fresh model and "
            "outfit%2 — leave ZERO trace of any prior model, original legs, or unwanted wardrobe from "
            "the input file(s).\n"
            "- Product accuracy (NON-NEGOTIABLE): feature OUR EXACT REAL PRODUCT from '%3' on her feet "
            "in crisp focus — matching its exact silhouette, heel shape and height, straps/closures, "
            "print/pattern, color, material, and hardware.\n"
            "- Clean starting frame: full %1 canvas, zero social UI icons, watermarks, logos, or text.\n")
            .arg(ctx.videoFormatLabel,
                 ctx.propertyFragments.trimmed().isEmpty()
                     ? QString{}
                     : QStringLiteral(" matching these A/B scene & styling properties: %1")
                           .arg(ctx.propertyFragments.trimmed()),
                 ctx.productImageFile);

        if (!ctx.seasonalGuidance.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Seasonal & weather coherence: %1\n").arg(ctx.seasonalGuidance.trimmed());
        }
        if (!ctx.productSummary.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Product-occasion & silhouette match: %1\n")
                          .arg(productStylingCoherenceInstruction(ctx.productSummary));
        }
        if (!ctx.adaptationNotes.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Adaptation notes: %1\n").arg(ctx.adaptationNotes.trimmed());
        }
        if (!ctx.refinementFixNote.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Specific refinement adjustment: %1\n").arg(ctx.refinementFixNote.trimmed());
        }
        prompt += QStringLiteral(
            "Save the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(ctx.outputImageFile);
        return prompt;
    }

    QString finalizeVideoAnimationPrompt(const QString &plannedPrompt,
                                         const PromptContext &ctx) const override
    {
        const QString productLabel = ctx.productSummary.isEmpty()
            ? QStringLiteral("high heels")
            : ctx.productSummary;
        const QString trimmed = plannedPrompt.trimmed();
        const bool hasBottomUpCue =
            trimmed.contains(QLatin1String("slow"), Qt::CaseInsensitive)
            && (trimmed.contains(QLatin1String("up"), Qt::CaseInsensitive)
                || trimmed.contains(QLatin1String("neck"), Qt::CaseInsensitive)
                || trimmed.contains(QLatin1String("bottom"), Qt::CaseInsensitive));
        if (!trimmed.isEmpty() && hasBottomUpCue)
        {
            return ensureTrailingPeriod(ensureVideoPrefix(trimmed));
        }
        return QStringLiteral(
            "Generate a video: Slow-motion close-up bottom-to-top camera reveal of the stylish woman "
            "walking gracefully forward wearing the exact featured %1. Begin tightly framed at the "
            "bottom on her feet and heels stepping in crisp slow motion, then smoothly glide and tilt "
            "the camera upward from the shoes along her legs and outfit up to her collarbone and neck, "
            "keeping the exact shoe design, outfit, and lighting unchanged with no text.")
            .arg(productLabel);
    }

    QString finalizeSecondStepVideoPrompt(const QString &plannedSecondPrompt,
                                          const PromptContext &ctx) const override
    {
        const QString productLabel = ctx.productSummary.isEmpty()
            ? QStringLiteral("heels")
            : ctx.productSummary;
        QString trimmed = plannedSecondPrompt.trimmed();
        if (!trimmed.isEmpty())
        {
            if (trimmed.startsWith(QLatin1String("Generate a video:"), Qt::CaseInsensitive))
            {
                trimmed = trimmed.mid(17).trimmed();
            }
            if (!trimmed.startsWith(QLatin1String("In the next video"), Qt::CaseInsensitive))
            {
                trimmed = QStringLiteral("In the next video, ") + trimmed;
            }
            return ensureTrailingPeriod(ensureVideoPrefix(trimmed));
        }
        return QStringLiteral(
            "Generate a video: In the next video, we see her walking confidently across 3 different "
            "dynamic camera views, alternating between a full-body wide shot showing the stylish model "
            "in full head-to-toe outfit and heels, a crisp low-angle close-up tracking the %1 in "
            "motion, and a sleek full-length editorial angle — keeping the exact same shoe design, "
            "outfit, lighting, and setting throughout with no text.")
            .arg(productLabel);
    }

    QString buildStillOrCarouselPrompt(const QString &plannedPrompt,
                                       const PromptContext &ctx,
                                       bool *outAttachReferenceScene) const override
    {
        return PropertiesGuidedFullMethod{}.buildStillOrCarouselPrompt(
            plannedPrompt, ctx, outAttachReferenceScene);
    }
};

const DirectSwapAnimateMethod directSwapMethod;
const VariantInImageThenAnimateMethod variantInImageMethod;
const PropertiesGuidedFullMethod propertiesFullMethod;
const EditorialPropertiesOnlyMethod editorialOnlyMethod;
const TwoStepRevealMethod twoStepRevealMethod;

const InspirationAdaptationMethod::Recorder directSwapRecorder(&directSwapMethod);
const InspirationAdaptationMethod::Recorder variantInImageRecorder(&variantInImageMethod);
const InspirationAdaptationMethod::Recorder propertiesFullRecorder(&propertiesFullMethod);
const InspirationAdaptationMethod::Recorder editorialOnlyRecorder(&editorialOnlyMethod);
const InspirationAdaptationMethod::Recorder twoStepRevealRecorder(&twoStepRevealMethod);
} // namespace

const QMap<QString, const InspirationAdaptationMethod *> &InspirationAdaptationMethod::all()
{
    return registry();
}

InspirationAdaptationMethod::Recorder::Recorder(const InspirationAdaptationMethod *method)
{
    if (method && !method->id().isEmpty())
    {
        registry().insert(method->id(), method);
    }
}

QList<const InspirationAdaptationMethod *> InspirationAdaptationMethod::orderedMethods(
    bool hasReferenceMedia, bool isVideoFormat)
{
    QList<const InspirationAdaptationMethod *> list;
    for (const InspirationAdaptationMethod *m : registry())
    {
        if (!m)
        {
            continue;
        }
        if (hasReferenceMedia && !m->supportsReferenceMedia())
        {
            continue;
        }
        if (!hasReferenceMedia && !m->supportsWithoutReferenceMedia())
        {
            continue;
        }
        if (!isVideoFormat && m->isTwoStepVideoStrategy())
        {
            continue;
        }
        list.append(m);
    }
    std::sort(list.begin(), list.end(),
              [](const InspirationAdaptationMethod *a, const InspirationAdaptationMethod *b) {
                  if (a->sortOrder() != b->sortOrder())
                  {
                      return a->sortOrder() < b->sortOrder();
                  }
                  return a->id() < b->id();
              });
    return list;
}

const InspirationAdaptationMethod *InspirationAdaptationMethod::selectForSlot(
    bool hasReferenceMedia,
    int slotIndex,
    int priorUsesOfReference,
    bool isExploration,
    const QString &referenceBestMethodId,
    const QString &globalWinningMethodId,
    bool isVideoFormat,
    const QHash<QString, int> &strategyGeneratedCounts,
    const QSet<QString> &earlyStoppedStrategyIds,
    bool forceFullCalibrationPriority)
{
    const QList<const InspirationAdaptationMethod *> allCandidates =
        orderedMethods(hasReferenceMedia, isVideoFormat);
    if (allCandidates.isEmpty())
    {
        return registry().value(QStringLiteral("editorial_ab"), nullptr);
    }

    // Filter out strategies early-stopped after >=4 published flops across >=2 products with 0 wins
    // (unless every candidate was early-stopped, in which case keep all as fallback).
    QList<const InspirationAdaptationMethod *> candidates;
    for (const auto *m : allCandidates)
    {
        if (!earlyStoppedStrategyIds.contains(m->id()))
        {
            candidates.append(m);
        }
    }
    if (candidates.isEmpty())
    {
        candidates = allCandidates;
    }
    if (candidates.size() == 1)
    {
        return candidates.first();
    }

    const QString preferredId = !referenceBestMethodId.isEmpty()
        ? referenceBestMethodId
        : globalWinningMethodId;
    const InspirationAdaptationMethod *preferred = registry().value(preferredId, nullptr);
    if (preferred && !candidates.contains(preferred))
    {
        preferred = nullptr;
    }

    // Identify strategies still in their one-time Cold-Start Calibration (< calibrationTargetCount(), default 8)
    QList<const InspirationAdaptationMethod *> calibrating;
    bool hasEstablishedCandidate = false;
    if (!strategyGeneratedCounts.isEmpty() || !earlyStoppedStrategyIds.isEmpty())
    {
        for (const auto *m : candidates)
        {
            const int target = m->calibrationTargetCount();
            const int existing = strategyGeneratedCounts.value(m->id(), 0);
            if (target > 0 && existing < target)
            {
                calibrating.append(m);
            }
            else
            {
                hasEstablishedCandidate = true;
            }
        }
    }

    // When at least one established strategy already exists (or a winner is known) AND 1+ strategies
    // still need initial calibration samples, give calibrating strategies 50% interleaved priority
    // (every odd slot: [Established, Calibrating, Established, Calibrating, ...]) — or 100% if forced!
    if (!calibrating.isEmpty() && (hasEstablishedCandidate || preferred != nullptr))
    {
        const bool isCalibrationSlot = forceFullCalibrationPriority || ((slotIndex % 2) == 1);
        if (isCalibrationSlot)
        {
            std::stable_sort(calibrating.begin(), calibrating.end(),
                             [&](const InspirationAdaptationMethod *a, const InspirationAdaptationMethod *b) {
                                 const int ca = strategyGeneratedCounts.value(a->id(), 0);
                                 const int cb = strategyGeneratedCounts.value(b->id(), 0);
                                 return ca < cb;
                             });
            const int lowestCount = strategyGeneratedCounts.value(calibrating.first()->id(), 0);
            QList<const InspirationAdaptationMethod *> tiedLowest;
            for (const auto *m : calibrating)
            {
                if (strategyGeneratedCounts.value(m->id(), 0) == lowestCount)
                {
                    tiedLowest.append(m);
                }
            }
            return tiedLowest[(qMax(0, slotIndex) / 2) % tiedLowest.size()];
        }

        // Paired control slot (other 50%): run proven winner or established strategy side-by-side
        if (preferred && !calibrating.contains(preferred))
        {
            return preferred;
        }
        QList<const InspirationAdaptationMethod *> established;
        for (const auto *m : candidates)
        {
            if (!calibrating.contains(m))
            {
                established.append(m);
            }
        }
        if (!established.isEmpty())
        {
            return established[(qMax(0, slotIndex) / 2 + priorUsesOfReference) % established.size()];
        }
    }

    // Exploration slots or every 3rd slot when a winner exists: rotate across all registered methods
    // so under-sampled Recorder methods keep getting measured over time.
    if (isExploration || !preferred || ((slotIndex + priorUsesOfReference) % 3 == 2))
    {
        if (preferred)
        {
            QList<const InspirationAdaptationMethod *> others;
            for (const auto *c : candidates)
            {
                if (c != preferred)
                {
                    others.append(c);
                }
            }
            if (!others.isEmpty())
            {
                return others[(slotIndex + priorUsesOfReference) % others.size()];
            }
        }
        return candidates[(slotIndex + priorUsesOfReference) % candidates.size()];
    }

    return preferred;
}

QDate InspirationAdaptationMethod::effectiveCurrentDate()
{
    const QString overrideStr = qEnvironmentVariable("QS_CURRENT_DATE_OVERRIDE").trimmed();
    if (!overrideStr.isEmpty())
    {
        const QDate parsed = QDate::fromString(overrideStr.left(10), Qt::ISODate);
        if (parsed.isValid())
        {
            return parsed;
        }
    }
    return QDate::currentDate();
}

QString InspirationAdaptationMethod::currentSeasonLabel(const QDate &date)
{
    const QDate d = date.isValid() ? date : QDate::currentDate();
    const QString monthName = QLocale::c().monthName(d.month());
    switch (d.month())
    {
    case 12:
    case 1:
    case 2:
        return QStringLiteral("Winter (%1 %2)").arg(monthName).arg(d.year());
    case 3:
    case 4:
    case 5:
        return QStringLiteral("Spring (%1 %2)").arg(monthName).arg(d.year());
    case 6:
    case 7:
    case 8:
        return QStringLiteral("Summer (%1 %2)").arg(monthName).arg(d.year());
    case 9:
    case 10:
        return QStringLiteral("Autumn (%1 %2)").arg(monthName).arg(d.year());
    case 11:
    default:
        return QStringLiteral("Late Autumn / Early Winter (%1 %2)").arg(monthName).arg(d.year());
    }
}

namespace
{
bool isOpenSummerFootwear(const QString &productText)
{
    static const QRegularExpression openFootwearRe(
        QStringLiteral("\\b(sandals?|open[-\\s]?toe|espadrilles?|flip[-\\s]?flops?|slides?|thong\\s+heels?|strappy\\s+sandals?)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return openFootwearRe.match(productText).hasMatch();
}

bool isWinterBootFootwear(const QString &productText)
{
    static const QRegularExpression bootRe(
        QStringLiteral("\\b(boots?|booties|snow\\s*boots?|fur[-\\s]?lined|ankle\\s+boots?|knee[-\\s]?high\\s+boots?|thigh[-\\s]?high\\s+boots?)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return bootRe.match(productText).hasMatch();
}

bool isTallBootFootwear(const QString &productText)
{
    static const QRegularExpression tallBootRe(
        QStringLiteral("\\b(thigh[-\\s]?high|over[-\\s]?the[-\\s]?knee|otk\\s+boots?|knee[-\\s]?high|tall\\s+boots?|long\\s+boots?|crotch\\s+boots?)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return tallBootRe.match(productText).hasMatch();
}

bool isAnkleBootFootwear(const QString &productText)
{
    static const QRegularExpression ankleRe(
        QStringLiteral("\\b(ankle\\s+boots?|booties?|chelsea\\s+boots?|short\\s+boots?)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return ankleRe.match(productText).hasMatch() && !isTallBootFootwear(productText);
}

bool isStatementEveningFootwear(const QString &productText)
{
    static const QRegularExpression stmtRe(
        QStringLiteral("\\b(rainbow|multicolor|glitter|rhinestone|crystal|sequin|diamante|neon|fairy|clear|transparent|pvc|lucite|pleaser|platform|ultra[-\\s]?high|sky[-\\s]?high|(1[2-9]|2[0-5])\\s*cm|[5-8]\\s*inch|corset|feather|faux\\s+fur|fluffy|leopard|cheetah|zebra|snakeskin|animal\\s+print|holographic|studs?|spikes?)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return stmtRe.match(productText).hasMatch();
}

bool isDelicateEveningFootwear(const QString &productText)
{
    static const QRegularExpression delicateRe(
        QStringLiteral("\\b(satin|silk|rhinestone|crystal|glitter|sequin|mesh|clear|transparent|pvc|lucite|bridal|wedding|feather|organza)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return delicateRe.match(productText).hasMatch();
}

bool isHighHeelOrStiletto(const QString &productText)
{
    static const QRegularExpression heelRe(
        QStringLiteral("\\b(stilettos?|high\\s+heels?|pumps?|heels?|slingbacks?|platforms?)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return heelRe.match(productText).hasMatch();
}
} // namespace

QString InspirationAdaptationMethod::seasonalGuardrailInstruction(const QString &productSummary,
                                                                  const QDate &date)
{
    const QDate d = date.isValid() ? date : effectiveCurrentDate();
    const QString seasonLbl = currentSeasonLabel(d);
    const bool openFootwear = isOpenSummerFootwear(productSummary);
    const bool bootFootwear = isWinterBootFootwear(productSummary);
    const int m = d.month();

    QString rule = QStringLiteral("Current calendar season is %1. ").arg(seasonLbl);
    if (m == 11 || m == 12 || m == 1 || m == 2)
    {
        rule += QStringLiteral(
            "Avoid out-of-season midsummer beach, poolside, swimsuit, or tropical resort backdrops. ");
        if (openFootwear)
        {
            rule += QStringLiteral(
                "Because this product is open-toe / sandal footwear in %1, style it EXCLUSIVELY in warm, "
                "plush INDOOR evening/party/luxury settings (marble hotel lobby, candlelit dinner lounge, "
                "holiday gala, chic boutique interior, carpeted penthouse) — NEVER outdoors in snow, ice, "
                "slush, frost, or paired with heavy winter parkas.")
                .arg(seasonLbl);
        }
        else
        {
            rule += QStringLiteral(
                "Use crisp autumn/winter city streets, upscale indoor hotel lobbies, boutiques, or evening venues "
                "(never pair delicate evening heels with deep snowbanks or ski gear).");
        }
    }
    else if (m >= 6 && m <= 8)
    {
        rule += QStringLiteral(
            "NEVER depict snow, frost, ice, winter blizzards, holiday/Christmas decor, or heavy winter coats/scarves/parkas in %1. ")
            .arg(seasonLbl);
        if (bootFootwear)
        {
            rule += QStringLiteral(
                "Because this product is a boot being shown in Summer, style it in a sleek season-neutral indoor "
                "runway/studio/boutique or chic transitional evening look — NEVER in snow or heavy winter outerwear.");
        }
        else
        {
            rule += QStringLiteral(
                "Favor warm sunlit city terraces, golden-hour avenues, garden courtyards, or airy luxury interiors.");
        }
    }
    else if (m >= 3 && m <= 5)
    {
        rule += QStringLiteral(
            "Avoid winter snow/ice/blizzards, Christmas decor, or heavy fur parkas in %1; favor fresh spring "
            "daylight, cafés, city avenues, galleries, or refined indoor settings (and never place sandals in snow).")
            .arg(seasonLbl);
    }
    else
    {
        rule += QStringLiteral(
            "Avoid midsummer beach/swimwear scenes and avoid deep winter blizzards; favor golden-hour autumn "
            "boulevards, cafés, or warm luxury indoor venues (style open-toe sandals indoors rather than cold outdoor streets).");
    }
    return rule.trimmed();
}

bool InspirationAdaptationMethod::hasTextSeasonalClash(const QString &sceneText,
                                                       const QString &productText,
                                                       const QDate &date,
                                                       QString *outReason)
{
    const QString s = sceneText.trimmed();
    if (s.isEmpty())
    {
        return false;
    }
    const QDate d = date.isValid() ? date : effectiveCurrentDate();
    const int m = d.month();

    static const QRegularExpression winterSnowRe(
        QStringLiteral("\\b(snow|snowy|snowing|snowfall|snowbank|blizzard|frosty|icy\\s+street|icicles|ski\\s+slope|apres[-\\s]?ski|winter\\s+wonderland|christmas\\s+tree|xmas|puffer\\s+coat|heavy\\s+parka)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression summerBeachRe(
        QStringLiteral("\\b(beach|poolside|swimming\\s+pool|bikini|swimsuit|swimwear|tropical\\s+island|ocean\\s+surf|palm\\s+beach|summer\\s+heatwave)\\b"),
        QRegularExpression::CaseInsensitiveOption);

    const auto snowMatch = winterSnowRe.match(s);
    const auto beachMatch = summerBeachRe.match(s);
    const bool openFootwear = isOpenSummerFootwear(productText);
    const bool bootFootwear = isWinterBootFootwear(productText);

    if (snowMatch.hasMatch() && openFootwear)
    {
        if (outReason)
        {
            *outReason = QStringLiteral("open-toe/sandal product clashes with wintry/snowy scene (\"%1\")")
                             .arg(snowMatch.captured(0));
        }
        return true;
    }
    if (beachMatch.hasMatch() && bootFootwear)
    {
        if (outReason)
        {
            *outReason = QStringLiteral("boot footwear clashes with beach/poolside scene (\"%1\")")
                             .arg(beachMatch.captured(0));
        }
        return true;
    }
    if (snowMatch.hasMatch() && (m >= 3 && m <= 9))
    {
        if (outReason)
        {
            *outReason = QStringLiteral("wintry/snowy scene (\"%1\") is out of season for %2")
                             .arg(snowMatch.captured(0), currentSeasonLabel(d));
        }
        return true;
    }
    if (beachMatch.hasMatch() && (m == 11 || m == 12 || m == 1 || m == 2))
    {
        if (outReason)
        {
            *outReason = QStringLiteral("summer beach/poolside scene (\"%1\") is out of season for %2")
                             .arg(beachMatch.captured(0), currentSeasonLabel(d));
        }
        return true;
    }
    return false;
}

bool InspirationAdaptationMethod::hasReferenceSeasonalClash(const QJsonObject &reference,
                                                            const QJsonObject &product,
                                                            const QDate &date,
                                                            QString *outReason)
{
    QStringList sceneParts{
        reference.value(QStringLiteral("title")).toString(),
        reference.value(QStringLiteral("notes")).toString(),
        reference.value(QStringLiteral("url")).toString()
    };
    QStringList prodParts{
        product.value(QStringLiteral("title")).toString(),
        product.value(QStringLiteral("category")).toString(),
        product.value(QStringLiteral("color")).toString()
    };
    for (const QJsonValue &cv : product.value(QStringLiteral("categories")).toArray())
    {
        prodParts << cv.toString();
    }
    return hasTextSeasonalClash(
        sceneParts.join(QLatin1Char(' ')),
        prodParts.join(QLatin1Char(' ')),
        date,
        outReason);
}

QString InspirationAdaptationMethod::productStylingCoherenceInstruction(const QString &productSummary)
{
    const QString text = productSummary.trimmed();
    if (text.isEmpty())
    {
        return QStringLiteral(
            "Match venue, occasion, and hemline cleanly to the exact catalog footwear so the shoes stay crisp and unobstructed.");
    }
    if (isTallBootFootwear(text))
    {
        return QStringLiteral(
            "Because this product is a tall / thigh-high / knee-high boot, NEVER place it in a conservative "
            "office/corporate/workplace cubicle setting and NEVER cover the boot shaft under wide-leg trousers or "
            "baggy jeans. Pair it exclusively with tall-boot-flattering silhouettes that showcase the full boot shaft "
            "(tailored mini skirt or fitted knit dress with an open structured coat, slit midi skirt/dress, or slim "
            "fitted tights/leggings) in upscale hotel lobby, warm modern interior, evening lounge, or chic city-avenue settings.");
    }
    if (isStatementEveningFootwear(text))
    {
        return QStringLiteral(
            "Because this product is a statement / evening / platform / embellished heel, NEVER place it in a "
            "conservative office/workwear cubicle or casual daytime gym/errand setting. Style it for upscale evening "
            "venues, luxury hotel lobbies, warm modern interiors, cocktail lounges, or chic editorial night-out scenes.");
    }
    if (isOpenSummerFootwear(text))
    {
        return QStringLiteral(
            "Because this product is open-toe / sandal footwear, keep it in warm upscale indoor hotel/lounge/evening "
            "or fair-weather editorial settings (never conservative office cubicles or outdoor snow/slush) with crisp "
            "ankle-clearing hems so the straps and heel stay fully visible.");
    }
    if (isWinterBootFootwear(text))
    {
        return QStringLiteral(
            "Keep the full boot silhouette unobstructed (cropped/slit trousers, midi slit skirt/dress, or tailored "
            "coat over fitted tights — never baggy hems covering the boot) in a venue matching the boot's formality.");
    }
    return QStringLiteral(
        "Match venue formality and hemline cleanly to the exact catalog heels (crisp ankle break, slit midi dress, "
        "or tailored coat) so the heel height and silhouette stay prominent and natural for the occasion.");
}

QString InspirationAdaptationMethod::adaptBeatActionForProduct(const QString &beatAction,
                                                               const QString &productText)
{
    QString out = beatAction.trimmed();
    if (out.isEmpty() || !isTallBootFootwear(productText))
    {
        return out;
    }
    static const QRegularExpression jeansRe(
        QStringLiteral("relaxed\\s+straight[-\\s]?leg\\s+denim\\s+jeans|plain\\s+dark\\s+straight[-\\s]?leg\\s+jeans|straight[-\\s]?leg\\s+jeans|baggy\\s+jeans"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression wideTrousersRe(
        QStringLiteral("tailored\\s+wide[-\\s]?leg\\s+wool\\s+trousers|tailored\\s+black\\s+wide[-\\s]?leg\\s+trousers|wide[-\\s]?leg\\s+trousers|fitted\\s+black\\s+trousers/tights|tailored\\s+trousers"),
        QRegularExpression::CaseInsensitiveOption);

    bool adapted = false;
    if (jeansRe.match(out).hasMatch())
    {
        out.replace(jeansRe, QStringLiteral("a fitted denim mini skirt with sheer black tights (full tall boot shaft completely visible)"));
        adapted = true;
    }
    if (wideTrousersRe.match(out).hasMatch())
    {
        out.replace(wideTrousersRe, QStringLiteral("a tailored wool mini skirt with sheer black tights (full tall boot shaft completely visible)"));
        adapted = true;
    }
    if (!adapted && !out.contains(QLatin1String("boot shaft"), Qt::CaseInsensitive))
    {
        out += QStringLiteral(" Keep hemline above the boot shaft (mini skirt, slit midi dress, or open coat over fitted tights) so the full tall boot stays prominently visible.");
    }
    return out;
}

bool InspirationAdaptationMethod::hasTextProductCompatibilityClash(const QString &sceneOrStrategyText,
                                                                   const QString &productText,
                                                                   const QDate &date,
                                                                   QString *outReason,
                                                                   bool checkOutfitSilhouette)
{
    if (hasTextSeasonalClash(sceneOrStrategyText, productText, date, outReason))
    {
        return true;
    }
    const QString s = sceneOrStrategyText.trimmed();
    const QString p = productText.trimmed();
    if (s.isEmpty() || p.isEmpty())
    {
        return false;
    }

    static const QRegularExpression officeWorkRe(
        QStringLiteral("\\b(office|workwear|work\\s+outfit|work\\s+heels?|office\\s+trousers?|office[-\\s]?to[-\\s]?dinner|desk[-\\s]?to[-\\s]?dinner|corporate|boardroom|business\\s+casual|business\\s+outfit|business\\s+suit|conference\\s+room|cubicle|job\\s+interview|workplace)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression winterSnowRe(
        QStringLiteral("\\b(snow|snowy|snowing|snowfall|snowbank|blizzard|frosty|icy\\s+street|icicles|ski\\s+slope|apres[-\\s]?ski|winter\\s+wonderland)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression athleticRe(
        QStringLiteral("\\b(gym|workout|athletic|sporty|athleisure|jogging|yoga|supermarket|grocery\\s+run)\\b"),
        QRegularExpression::CaseInsensitiveOption);

    const bool tallBoot = isTallBootFootwear(p);
    const bool anyBoot = isWinterBootFootwear(p);
    const bool ankleBoot = isAnkleBootFootwear(p);
    const bool stmtEvening = isStatementEveningFootwear(p);
    const bool openSandal = isOpenSummerFootwear(p);
    const bool delicateEvening = isDelicateEveningFootwear(p);

    const auto officeMatch = officeWorkRe.match(s);
    if (officeMatch.hasMatch())
    {
        if (tallBoot)
        {
            if (outReason)
            {
                *outReason = QStringLiteral("tall/thigh-high boot clashes with office/work context (\"%1\")")
                                 .arg(officeMatch.captured(0));
            }
            return true;
        }
        if (anyBoot && !ankleBoot)
        {
            if (outReason)
            {
                *outReason = QStringLiteral("non-ankle boot clashes with office/work context (\"%1\")")
                                 .arg(officeMatch.captured(0));
            }
            return true;
        }
        if (stmtEvening)
        {
            if (outReason)
            {
                *outReason = QStringLiteral("statement/party/platform footwear clashes with office/work context (\"%1\")")
                                 .arg(officeMatch.captured(0));
            }
            return true;
        }
        if (openSandal)
        {
            if (outReason)
            {
                *outReason = QStringLiteral("open-toe/sandal footwear clashes with office/work context (\"%1\")")
                                 .arg(officeMatch.captured(0));
            }
            return true;
        }
    }

    const auto snowMatch = winterSnowRe.match(s);
    if (snowMatch.hasMatch() && delicateEvening && !anyBoot)
    {
        if (outReason)
        {
            *outReason = QStringLiteral("delicate evening/satin/crystal heel clashes with snowy outdoor scene (\"%1\")")
                             .arg(snowMatch.captured(0));
        }
        return true;
    }

    const auto athleticMatch = athleticRe.match(s);
    if (athleticMatch.hasMatch() && (isHighHeelOrStiletto(p) || tallBoot))
    {
        if (outReason)
        {
            *outReason = QStringLiteral("high-heel/stiletto footwear clashes with gym/athleisure setting (\"%1\")")
                             .arg(athleticMatch.captured(0));
        }
        return true;
    }

    if (checkOutfitSilhouette && tallBoot)
    {
        static const QRegularExpression hidingTallBootRe(
            QStringLiteral("\\b(wide[-\\s]?leg\\s+trousers?|baggy\\s+jeans|cargo\\s+pants|palazzo\\s+pants|floor[-\\s]?length\\s+gown)\\b"),
            QRegularExpression::CaseInsensitiveOption);
        const auto hideMatch = hidingTallBootRe.match(s);
        if (hideMatch.hasMatch() && !s.contains(QLatin1String("slit"), Qt::CaseInsensitive))
        {
            if (outReason)
            {
                *outReason = QStringLiteral("outfit silhouette (\"%1\") would hide tall/thigh-high boot shaft")
                                 .arg(hideMatch.captured(0));
            }
            return true;
        }
    }

    return false;
}

bool InspirationAdaptationMethod::hasReferenceProductCompatibilityClash(const QJsonObject &reference,
                                                                        const QJsonObject &product,
                                                                        const QDate &date,
                                                                        QString *outReason)
{
    QStringList sceneParts{
        reference.value(QStringLiteral("title")).toString(),
        reference.value(QStringLiteral("notes")).toString(),
        reference.value(QStringLiteral("url")).toString()
    };
    QStringList prodParts{
        product.value(QStringLiteral("title")).toString(),
        product.value(QStringLiteral("category")).toString(),
        product.value(QStringLiteral("color")).toString()
    };
    for (const QJsonValue &cv : product.value(QStringLiteral("categories")).toArray())
    {
        prodParts << cv.toString();
    }
    return hasTextProductCompatibilityClash(
        sceneParts.join(QLatin1Char(' ')),
        prodParts.join(QLatin1Char(' ')),
        date,
        outReason,
        false);
}

QString InspirationAdaptationMethod::buildBeliefOppositionFrameAPrompt(
    const PromptContext &ctx,
    const QString &beliefADirection)
{
    const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
    QString prompt = marker + QStringLiteral(
        "Generate a clean, natural %1 women's fashion-editorial starting frame for Beat 1 ('BEFORE / BELIEF A') "
        "of a visual style-opposition video.\n"
        "- Subject & framing: stylish woman photographed full-length or three-quarter-to-floor (wearable everyday "
        "quiet-luxury outfit: tailored trousers or dark straight jeans, knit sweater/wool coat, leather handbag, "
        "chic daylight boutique mirror, hallway, or city sidewalk). NEVER male-gaze or leg-only fetish framing.\n"
        "- Beat 1 ('Belief A') footwear to show here: %2\n"
        "- Keep the pose natural, relaxed, and ready for a matching 'After' shot from the exact same camera angle.\n"
        "- Full %1 canvas, zero watermarks, zero text overlays, zero social icons.\n")
        .arg(ctx.videoFormatLabel,
             beliefADirection.trimmed().isEmpty()
                 ? QStringLiteral("plain low flat shoes / basic kitten heels or casual flat sneakers")
                 : beliefADirection.trimmed());
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Seasonal & weather coherence: %1\n").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!ctx.propertyFragments.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Styling & lighting cues: %1\n").arg(ctx.propertyFragments.trimmed());
    }
    prompt += QStringLiteral(
        "Save the result in the current working directory as exactly '%1'.\n"
        "Reply with just the output file name.")
        .arg(ctx.outputImageFile);
    return prompt;
}

QString InspirationAdaptationMethod::buildBeliefOppositionFrameBPrompt(
    const PromptContext &ctx,
    const QString &frameAFile,
    const QString &beliefBDirection)
{
    const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
    QString prompt = marker + QStringLiteral(
        "You are given TWO image files in the current working directory:\n"
        "1. '%1' — Beat 1 ('BEFORE / BELIEF A') showing our model in her outfit and setting.\n"
        "2. '%2' — OUR EXACT REAL PRODUCT%3.\n\n"
        "Generate Beat 2 ('AFTER / BELIEF B' — exact Frame 0 for the hero reveal) in %4 format by keeping the "
        "EXACT SAME woman, exact same outfit, exact same room/street background, lighting, and camera angle from '%1', "
        "while upgrading ONLY her footwear and confident posture:\n"
        "- Footwear swap (NON-NEGOTIABLE): completely replace the Beat 1 footwear from '%1' with OUR EXACT REAL PRODUCT "
        "from '%2' (exact silhouette, heel height/shape, color, material, straps, hardware — zero blending with Beat 1 shoes).\n"
        "- Visual upgrade direction: %5\n"
        "- Clean full %4 canvas, zero watermarks, zero text overlays, zero social UI.\n")
        .arg(frameAFile,
             ctx.productImageFile,
             ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary),
             ctx.videoFormatLabel,
             beliefBDirection.trimmed().isEmpty()
                 ? QStringLiteral("Noticeably taller, sharper silhouette and confident editorial stance wearing our exact heels.")
                 : beliefBDirection.trimmed());
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Seasonal & weather coherence: %1\n").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!ctx.refinementFixNote.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Specific refinement adjustment: %1\n").arg(ctx.refinementFixNote.trimmed());
    }
    prompt += QStringLiteral(
        "Save the result in the current working directory as exactly '%1'.\n"
        "Do not modify the input files. Reply with just the output file name.")
        .arg(ctx.outputImageFile);
    return prompt;
}

QString InspirationAdaptationMethod::buildOutfitUpgradeStepPrompt(
    const PromptContext &ctx,
    int stepNumber,
    int totalSteps,
    const QString &previousFrameFile,
    const QString &stepAction)
{
    const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
    const bool isFirst = (stepNumber <= 1 || previousFrameFile.trimmed().isEmpty());
    const bool isFinal = (stepNumber >= totalSteps);

    QString prompt = marker;
    if (isFirst)
    {
        prompt += QStringLiteral(
            "Generate Step 1/%1 of a Kerina Wang-style step-by-step women's outfit upgrade in %2 format.\n"
            "- Setting & framing: bright, clean full-length mirror or boutique dressing room in natural daylight, "
            "showing a stylish woman head-to-toe with clear floor space around her shoes.\n"
            "- Step 1 look (the basic 'Before' base): %3\n"
            "- Keep the styling clean, relatable, and female-saveable (never fetish or overly revealing).\n"
            "- Clean full %2 canvas, zero text overlays, zero watermarks, zero social UI.\n")
            .arg(totalSteps)
            .arg(ctx.videoFormatLabel, stepAction);
    }
    else if (!isFinal)
    {
        prompt += QStringLiteral(
            "You are given '%1' (Step %2/%3 of our step-by-step outfit upgrade) in the current working directory.\n"
            "Generate Step %4/%3 in %5 format by keeping the EXACT SAME woman, face/hair, pose, mirror/room background, "
            "lighting, and camera angle from '%1', while adding ONLY this single styling upgrade:\n"
            "- Step %4 upgrade: %6\n"
            "- Do NOT change the room, lighting, or camera distance so the step-by-step progression cuts seamlessly.\n"
            "- Clean full %5 canvas, zero text overlays, zero watermarks.\n")
            .arg(previousFrameFile)
            .arg(stepNumber - 1)
            .arg(totalSteps)
            .arg(stepNumber)
            .arg(ctx.videoFormatLabel, stepAction);
    }
    else
    {
        prompt += QStringLiteral(
            "You are given TWO image files in the current working directory:\n"
            "1. '%1' — Step %2/%3 of our step-by-step outfit upgrade (with the upgraded base outfit already styled).\n"
            "2. '%4' — OUR EXACT REAL PRODUCT%5.\n\n"
            "Generate the FINAL HERO Step %3/%3 in %6 format by keeping the EXACT SAME woman, upgraded outfit, "
            "background, lighting, and camera angle from '%1', while completing the transformation with OUR EXACT PRODUCT:\n"
            "- Final footwear upgrade (NON-NEGOTIABLE): replace the plain footwear in '%1' with OUR EXACT REAL PRODUCT "
            "from '%4' (exact silhouette, heel height/shape, color, material, straps, hardware).\n"
            "- Final step direction: %7\n"
            "- Clean full %6 canvas, zero text overlays, zero watermarks, zero social UI.\n")
            .arg(previousFrameFile)
            .arg(stepNumber - 1)
            .arg(totalSteps)
            .arg(ctx.productImageFile,
                 ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary),
                 ctx.videoFormatLabel,
                 stepAction);
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Seasonal & weather coherence: %1\n").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!ctx.productSummary.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Product-occasion & silhouette match: %1\n")
                      .arg(productStylingCoherenceInstruction(ctx.productSummary));
    }
    if (!ctx.refinementFixNote.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Specific refinement adjustment: %1\n").arg(ctx.refinementFixNote.trimmed());
    }
    prompt += QStringLiteral(
        "Save the result in the current working directory as exactly '%1'.\n"
        "Do not modify input files. Reply with just the output file name.")
        .arg(ctx.outputImageFile);
    return prompt;
}

QString InspirationAdaptationMethod::buildInspiringQuoteFramePrompt(
    const PromptContext &ctx,
    const QString &visualDirection)
{
    const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
    QString prompt = marker + QStringLiteral(
        "You are given '%1' — OUR EXACT REAL PRODUCT%2 — in the current working directory.\n"
        "Generate an aspirational, Pinterest/TikTok-saveable %3 quiet-luxury fashion-editorial starting frame "
        "(Mia Croft / layrs & layrs aesthetic) designed as pixel-locked Frame 0 for a short 5-second video with "
        "a clean editorial quote overlay:\n"
        "- Full-outfit female-gaze framing (NON-NEGOTIABLE): show a cohesive, wearable head-to-toe or three-quarter-to-floor "
        "luxury outfit (tailored wool coat or trench, structured leather handbag, dark jeans / sheer tights / midi skirt, "
        "clean architectural city street, café terrace, or minimalist boutique hallway). NEVER leg-only fetish crops or "
        "rear-view bedroom posing.\n"
        "- Visual mood & composition: %4\n"
        "- Product accuracy (NON-NEGOTIABLE): feature OUR EXACT REAL PRODUCT from '%1' prominently on the model's feet "
        "(exact silhouette, heel shape/height, color, material, straps, hardware).\n"
        "- Leave subtle clean breathing room in the upper-middle third for a short serif quote overlay added later.\n"
        "- Full %3 canvas, zero embedded text, zero watermarks, zero social UI.\n")
        .arg(ctx.productImageFile,
             ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary),
             ctx.videoFormatLabel,
             visualDirection.trimmed().isEmpty()
                 ? QStringLiteral("Warm editorial daylight, composed confident stride, effortless quiet-luxury styling.")
                 : visualDirection.trimmed());
    if (!ctx.propertyFragments.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- A/B styling cues: %1\n").arg(ctx.propertyFragments.trimmed());
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Seasonal & weather coherence: %1\n").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!ctx.productSummary.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Product-occasion & silhouette match: %1\n")
                      .arg(productStylingCoherenceInstruction(ctx.productSummary));
    }
    if (!ctx.refinementFixNote.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Specific refinement adjustment: %1\n").arg(ctx.refinementFixNote.trimmed());
    }
    prompt += QStringLiteral(
        "Save the result in the current working directory as exactly '%1'.\n"
        "Do not modify the input file. Reply with just the output file name.")
        .arg(ctx.outputImageFile);
    return prompt;
}

QString InspirationAdaptationMethod::buildEducationalCarouselPrompt(
    const PromptContext &ctx,
    const QString &topicTitle,
    const QString &topicVisualGuidance)
{
    QString out = QStringLiteral(
        "Create a cohesive, Pinterest-saveable 4-slide women's fashion-education carousel teaching \"%1\" "
        "while featuring OUR EXACT REAL PRODUCT (%2) cleanly in the styling examples.\n"
        "- Visual lesson structure: %3\n"
        "- Slide 1: Eye-catching full-outfit editorial hook frame illustrating the styling rule.\n"
        "- Slide 2: Clear outfit proportion / color-harmony breakdown in wearable women's wardrobe pieces.\n"
        "- Slide 3: Real-life styling detail pairing outerwear, handbag, and footwear cleanly.\n"
        "- Slide 4: Hero final full-outfit look wearing OUR EXACT REAL PRODUCT prominently.\n"
        "- Keep all 4 slides clean, bright, female-saveable quiet-luxury photography (zero watermarks, zero baked-in "
        "gibberish text — slide captions are overlaid cleanly afterward).")
        .arg(topicTitle,
             ctx.productSummary.isEmpty() ? QStringLiteral("our catalog footwear") : ctx.productSummary,
             topicVisualGuidance);
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        out += QStringLiteral(" ") + ensureTrailingPeriod(ctx.seasonalGuidance);
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildWalkingOutfitUpgradeFramePrompt(
    const PromptContext &ctx,
    int beatNumber,
    int totalBeats,
    const QString &previousFrameFile,
    const QString &beatAction)
{
    const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
    const bool isFirst = (beatNumber <= 1 || previousFrameFile.trimmed().isEmpty());
    const QString adaptedAction = adaptBeatActionForProduct(beatAction, ctx.productSummary);
    QString prompt = marker;
    if (isFirst)
    {
        prompt += QStringLiteral(
            "You are given '%1' — OUR EXACT REAL PRODUCT%2 — in the current working directory.\n"
            "Generate Beat 1/%3 of a quick walking clothing-upgrade video in %4 format:\n"
            "- Action & framing (NON-NEGOTIABLE): photograph a stylish woman FULL-LENGTH actively walking forward "
            "mid-stride along an upscale editorial setting (luxury light-colored hotel lobby, warm modern gallery, "
            "or snowy luxury city avenue) with crisp head-to-toe framing and clear floor visibility around her shoes. "
            "NEVER standing still in front of a bedroom mirror, NEVER male-gaze leg-only crops.\n"
            "- Beat 1 clothing & styling: %5\n"
            "- Product accuracy (NON-NEGOTIABLE): she MUST already be wearing OUR EXACT REAL PRODUCT from '%1' "
            "prominently on her feet (exact silhouette, heel height/shape, color, material, straps, hardware).\n"
            "- Clean full %4 canvas, zero text overlays, zero watermarks, zero social UI.\n")
            .arg(ctx.productImageFile,
                 ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary),
                 QString::number(totalBeats),
                 ctx.videoFormatLabel,
                 adaptedAction);
    }
    else
    {
        prompt += QStringLiteral(
            "You are given TWO image files in the current working directory:\n"
            "1. '%1' — Beat %2/%3 of our continuous walking clothing-upgrade sequence.\n"
            "2. '%4' — OUR EXACT REAL PRODUCT%5.\n\n"
            "Generate Beat %6/%3 in %7 format for a seamless mid-stride quick-cut outfit switch:\n"
            "- Identity, stride & setting lock (NON-NEGOTIABLE): keep the EXACT SAME woman (face, hair, build), "
            "the EXACT SAME forward walking mid-stride pose, camera distance, lens perspective, lighting, and exact "
            "background from '%1' so a hard cut between short walking clips feels instantaneous.\n"
            "- Clothing style/color upgrade for Beat %6: %8\n"
            "- Product accuracy (NON-NEGOTIABLE): keep OUR EXACT REAL PRODUCT from '%4' sharp, accurate, and "
            "prominent on her feet (exact silhouette, heel height/shape, color, material, straps, hardware).\n"
            "- Clean full %7 canvas, zero text overlays, zero watermarks, zero social UI.\n")
            .arg(previousFrameFile)
            .arg(beatNumber - 1)
            .arg(totalBeats)
            .arg(ctx.productImageFile,
                 ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary))
            .arg(beatNumber)
            .arg(ctx.videoFormatLabel, adaptedAction);
    }
    if (!ctx.propertyFragments.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Background & lighting cues: %1\n").arg(ctx.propertyFragments.trimmed());
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Seasonal & weather coherence: %1\n").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!ctx.productSummary.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Product-occasion & silhouette match: %1\n")
                      .arg(productStylingCoherenceInstruction(ctx.productSummary));
    }
    if (!ctx.refinementFixNote.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Specific refinement adjustment: %1\n").arg(ctx.refinementFixNote.trimmed());
    }
    prompt += QStringLiteral(
        "Save the result in the current working directory as exactly '%1'.\n"
        "Do not modify the input files. Reply with just the output file name.")
        .arg(ctx.outputImageFile);
    return prompt;
}

QString InspirationAdaptationMethod::buildWalkingOutfitUpgradeVideoPrompt(
    const PromptContext &ctx,
    int beatNumber,
    int totalBeats,
    const QString &beatAction,
    const QString &plannedPrompt)
{
    const QString adaptedAction = adaptBeatActionForProduct(beatAction, ctx.productSummary);
    QString out = QStringLiteral(
        "Generate a video: From frame 0 with immediate smooth forward motion, the exact same single woman "
        "continues walking briskly and confidently forward in her Beat %1/%2 outfit (%3) while wearing "
        "the exact catalog footwear%4 cleanly in full-length frame. Maintain a steady, smooth forward-tracking "
        "editorial camera at the exact same angle and distance with zero camera cuts, zero pauses, zero morphing, "
        "and crisp focus on both the flowing garment and the footwear as she strides. Keep any handheld bag "
        "strictly in the exact same single hand with the opposite hand empty (never duplicate a second bag or "
        "switch hands).")
        .arg(beatNumber)
        .arg(totalBeats)
        .arg(adaptedAction.isEmpty()
                 ? QStringLiteral("upgraded chic editorial outfit")
                 : adaptedAction,
             ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary));
    if (!plannedPrompt.trimmed().isEmpty() && beatNumber >= totalBeats)
    {
        out += QStringLiteral(" Finishing beat mood: %1").arg(plannedPrompt.trimmed());
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        out += QStringLiteral(" %1").arg(ensureTrailingPeriod(ctx.seasonalGuidance));
    }
    out += QStringLiteral(
        " Audio: crisp high-heel footsteps clicking on the floor and subtle ambience ONLY — "
        "strictly NO spoken voice, NO dialogue, NO narration, NO music.");
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildMultiCameraViewsVideoPrompt(
    const PromptContext &ctx,
    const QString &plannedPrompt,
    int cameraViewCount)
{
    const int views = qBound(4, cameraViewCount, 12);
    const QString prodLabel = ctx.productSummary.trimmed().isEmpty()
        ? QStringLiteral("our exact catalog heels")
        : ctx.productSummary.trimmed();

    QString actionHint = plannedPrompt.trimmed();
    actionHint.remove(QRegularExpression(QStringLiteral("^Generate\\s+a\\s+video:\\s*"),
                                         QRegularExpression::CaseInsensitiveOption));
    actionHint.remove(QRegularExpression(
        QStringLiteral("\\b(with\\s+no\\s+cuts|zero\\s+camera\\s+cuts|no\\s+cuts|single\\s+static\\s+camera|one\\s+single\\s+camera\\s+view)\\b"),
        QRegularExpression::CaseInsensitiveOption));
    actionHint = actionHint.simplified();

    QString out = QStringLiteral(
        "Generate a video: Start seamlessly on frame 0 from the EXACT attached starting image with immediate "
        "smooth live motion (same woman, same outfit, same setting, same %1), then elevate the clip with "
        "a dynamic fashion-editorial multi-angle edit featuring %2 distinct, rapid camera views (~0.8s per view) "
        "in crisp cinematic cuts:\n"
        "1) Opening hero full-length view matching the exact starting frame as she begins moving,\n"
        "2) Low-angle ground-level tracking view following the %1 stepping cleanly forward,\n"
        "3) Tight side-profile close-up showcasing the exact heel height, curve, and toe silhouette,\n"
        "4) Three-quarter front editorial stride capturing coat/dress flow and confident posture,\n"
        "5) Rear three-quarter tracking angle highlighting the back heel profile mid-step,\n"
        "6) Diagonal macro detail shot of the material sheen, straps, and hardware catching the light,\n"
        "7) Medium waist-to-floor sweep framing outfit, handbag, and footwear together,\n"
        "8) High-angle over-the-shoulder downward perspective looking toward the stepping heels,\n"
        "9) Dramatic low-angle upward runway hero shot elongating her stride,\n"
        "10) Confident full-length finishing editorial view showcasing the complete look and exact footwear.\n"
        "STRICT CONTINUITY ACROSS ALL %2 CAMERA VIEWS: Keep the EXACT SAME subject count, exact same woman "
        "(face, hair, build), exact same outfit, exact same environment/lighting, and exact same %1 from the "
        "starting image in every single camera view — zero wardrobe changes, zero shoe morphing, zero frozen "
        "frames, zero text overlays, zero watermarks.")
        .arg(prodLabel)
        .arg(views);
    if (!actionHint.isEmpty())
    {
        out += QStringLiteral(" Scene motion cue: %1").arg(ensureTrailingPeriod(actionHint));
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        out += QStringLiteral(" %1").arg(ensureTrailingPeriod(ctx.seasonalGuidance));
    }
    if (!ctx.productSummary.trimmed().isEmpty())
    {
        out += QStringLiteral(" %1").arg(ensureTrailingPeriod(productStylingCoherenceInstruction(ctx.productSummary)));
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildMultiProductSameOutfitSlidePrompt(
    const PromptContext &ctx,
    int slideNumber,
    int totalSlides,
    const QString &slideProductSummary,
    const QString &slideProductFile,
    const QString &anchorSlideFile)
{
    const QString prodLabel = slideProductSummary.trimmed().isEmpty()
        ? ctx.productSummary
        : slideProductSummary.trimmed();
    const QString prodFile = slideProductFile.trimmed().isEmpty()
        ? ctx.productImageFile
        : slideProductFile.trimmed();
    const bool isAnchor = (slideNumber <= 1 || anchorSlideFile.trimmed().isEmpty());

    QString out;
    if (isAnchor)
    {
        out = QStringLiteral(
            "Slide 1/%1 of a luxury women's 'Same Outfit, %1 Close Heels — Which Wins?' TikTok photo carousel.\n"
            "- Subject & framing (NON-NEGOTIABLE): photograph ONE stylish woman FULL-LENGTH head-to-toe in a "
            "clean, timeless quiet-luxury outfit (fitted knit top, tailored structured wool coat worn open, "
            "sleek leather handbag, crisp silhouette that leaves her ankles/footwear 100% unobstructed) standing "
            "confidently or taking one poised step in a bright luxury editorial setting (luxury light-colored hotel "
            "lobby, warm modern gallery, or crisp luxury avenue). NEVER leg-only fetish crops, NEVER cropped faces.\n"
            "- Footwear on THIS Slide 1 (NON-NEGOTIABLE): she MUST wear OUR EXACT REAL PRODUCT from '%2'%3 "
            "sharply and prominently on both feet.\n"
            "- Leave clean uncluttered breathing room at the very top margin and bottom third so a crisp editorial "
            "badge/caption never overlaps her face.\n"
            "- Zero embedded text, zero watermarks, zero social UI icons.")
            .arg(totalSlides)
            .arg(prodFile,
                 prodLabel.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(prodLabel));
    }
    else
    {
        out = QStringLiteral(
            "Slide %1/%2 of our 'Same Outfit, %2 Close Heels — Which Wins?' TikTok photo carousel.\n"
            "- LOCKED ANCHOR CONTINUITY (NON-NEGOTIABLE): Use '%3' (Slide 1) as the exact locked base — preserve "
            "the EXACT SAME woman (face, hair, body), exact same outfit, exact same pose, exact same background, "
            "lighting, and camera angle so swiping from Slide 1 to Slide %1 makes ONLY the shoes transform!\n"
            "- Footwear swap on THIS Slide %1 (NON-NEGOTIABLE): completely replace the shoes from '%3' with the "
            "NEW REAL PRODUCT shown in '%4'%5 — match its exact silhouette, heel height/shape, color, material, "
            "straps, and hardware with zero blending from Slide 1's shoes.\n"
            "- Zero embedded text, zero watermarks, zero social UI icons.")
            .arg(slideNumber)
            .arg(totalSlides)
            .arg(anchorSlideFile,
                 prodFile,
                 prodLabel.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(prodLabel));
    }
    if (!ctx.propertyFragments.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Setting & lighting cues: %1").arg(ctx.propertyFragments.trimmed());
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Seasonal & weather coherence: %1").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!prodLabel.isEmpty())
    {
        out += QStringLiteral("\n- Product-occasion & silhouette match: %1")
                   .arg(productStylingCoherenceInstruction(prodLabel));
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildMultiProductLineupSlidePrompt(
    const PromptContext &ctx,
    int slideNumber,
    int totalSlides,
    const QString &slideProductSummary,
    const QString &slideProductFile,
    const QString &slideSceneBrief)
{
    const QString prodLabel = slideProductSummary.trimmed().isEmpty()
        ? ctx.productSummary
        : slideProductSummary.trimmed();
    const QString prodFile = slideProductFile.trimmed().isEmpty()
        ? ctx.productImageFile
        : slideProductFile.trimmed();
    const QString adaptedBrief = adaptBeatActionForProduct(slideSceneBrief, prodLabel);

    QString out = QStringLiteral(
        "Slide %1/%2 of a high-contrast women's multi-product footwear comparison carousel.\n"
        "- THIS slide's distinct look, setting & composition (NON-NEGOTIABLE): %3\n"
        "- Female-gaze editorial framing: full-length or three-quarter-to-floor cohesive luxury outfit showing "
        "natural styling and clear floor visibility around the shoes (NEVER leg-only fetish crops, NEVER look "
        "identical to any other slide in this set).\n"
        "- Footwear on THIS Slide %1 (NON-NEGOTIABLE): feature OUR EXACT REAL PRODUCT from '%4'%5 accurately "
        "and prominently on the model's feet (exact silhouette, heel height/shape, color, material, straps, hardware).\n"
        "- Leave clean breathing room near the bottom third / top edge so editorial captions never cover the face.\n"
        "- Zero embedded text, zero watermarks, zero social UI icons.")
        .arg(slideNumber)
        .arg(totalSlides)
        .arg(adaptedBrief.isEmpty()
                 ? QStringLiteral("Chic full-length editorial look tailored to this exact pair of heels in an upscale setting.")
                 : adaptedBrief,
             prodFile,
             prodLabel.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(prodLabel));
    if (!ctx.propertyFragments.trimmed().isEmpty() && slideNumber == 1)
    {
        out += QStringLiteral("\n- Opening ambiance cue: %1").arg(ctx.propertyFragments.trimmed());
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Seasonal & weather coherence: %1").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!prodLabel.isEmpty())
    {
        out += QStringLiteral("\n- Product-occasion & silhouette match: %1")
                   .arg(productStylingCoherenceInstruction(prodLabel));
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildSingleProductFourOutfitsSlidePrompt(
    const PromptContext &ctx,
    int slideNumber,
    int totalSlides,
    const QString &slideOutfitBrief)
{
    const QString adaptedBrief = adaptBeatActionForProduct(slideOutfitBrief, ctx.productSummary);
    QString out = QStringLiteral(
        "Slide %1/%2 of a saveable '1 Pair of Heels, %2 Distinct Outfits' women's fashion-editorial carousel.\n"
        "- THIS slide's unique outfit, pose & camera framing (NON-NEGOTIABLE): %3\n"
        "- Slide variety rule: each slide MUST show a COMPLETELY DIFFERENT outfit, different pose, and noticeably "
        "different composition/setting from the other slides — NEVER repeat the same outfit or tiny angle shift.\n"
        "- Product accuracy (NON-NEGOTIABLE): feature OUR EXACT REAL PRODUCT from '%4'%5 prominently and accurately "
        "on the model's feet.\n"
        "- Female-gaze quiet-luxury photography; leave clean breathing room in the bottom third / upper margin so "
        "captions never cover the model's face.\n"
        "- Zero embedded text, zero watermarks, zero social UI icons.")
        .arg(slideNumber)
        .arg(totalSlides)
        .arg(adaptedBrief.isEmpty()
                 ? QStringLiteral("Chic full-length quiet-luxury winter outfit highlighting our exact heels.")
                 : adaptedBrief,
             ctx.productImageFile,
             ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary));
    if (!ctx.propertyFragments.trimmed().isEmpty() && (slideNumber == 1 || slideNumber == totalSlides))
    {
        out += QStringLiteral("\n- Setting & lighting cues: %1").arg(ctx.propertyFragments.trimmed());
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Seasonal & weather coherence: %1").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!ctx.productSummary.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Product-occasion & silhouette match: %1")
                   .arg(productStylingCoherenceInstruction(ctx.productSummary));
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildSingleImageEditorialPrompt(
    const PromptContext &ctx,
    const QString &subFormat,
    const QStringList &companionProductFiles,
    const QStringList &companionProductSummaries)
{
    const bool isGrid = (subFormat == QLatin1String("multi_product_comparison_grid")
                         || subFormat == QLatin1String("single_image_4pair_grid_reel"))
        && companionProductFiles.size() >= 2;
    QString out;
    if (isGrid)
    {
        const int n = qMin(4, companionProductFiles.size());
        QStringList quadLines;
        const QStringList quadPos{
            QStringLiteral("Top-Left (Look #1)"),
            QStringLiteral("Top-Right (Look #2)"),
            QStringLiteral("Bottom-Left (Look #3)"),
            QStringLiteral("Bottom-Right (Look #4)")
        };
        for (int i = 0; i < n; ++i)
        {
            const QString sum = (i < companionProductSummaries.size() && !companionProductSummaries[i].isEmpty())
                ? QStringLiteral(" (%1)").arg(companionProductSummaries[i])
                : QString{};
            quadLines << QStringLiteral("  - %1: exact product from '%2'%3 worn in a chic tailored look highlighting the shoes cleanly.")
                             .arg(quadPos.value(i), companionProductFiles[i], sum);
        }
        out = QStringLiteral(
            "Create ONE crisp, magazine-grade %1 luxury fashion-editorial %2 comparison moodboard collage "
            "with hairline warm-ivory borders separating %3 equal panels so women can compare and vote for their favorite heels:\n%4\n"
            "- Keep all panels unified in warm editorial daylight / luxury marble aesthetic, crisp focus on each "
            "distinct pair of shoes, zero duplicate shoes across panels.\n"
            "- Leave a clean top margin strip (~20% height) so an editorial title sits safely below TikTok's top Search bar and inside the 3:4 profile grid crop.\n"
            "- Zero baked text, zero numbers, zero watermarks, zero social UI.")
            .arg(ctx.videoFormatLabel,
                 n >= 4 ? QStringLiteral("2x2") : QStringLiteral("split-panel"))
            .arg(n)
            .arg(quadLines.join(QLatin1Char('\n')));
    }
    else
    {
        out = QStringLiteral(
            "Create ONE scroll-stopping, magazine-grade %1 women's quiet-luxury fashion-editorial photograph "
            "featuring OUR EXACT REAL PRODUCT from '%2'%3, composed to become a 5-second slow-zoom editorial quote reel:\n"
            "- Full-length female-gaze framing (NON-NEGOTIABLE): stylish woman striding confidently in a cohesive "
            "wearable luxury outfit (structured coat or slit midi dress, leather handbag, crisp floor visibility "
            "around our exact heels). NEVER leg-only fetish crops.\n"
            "- Leave generous, uncluttered architectural breathing room in the upper-top 25% of the frame (top of her head starting around 25-28% down) "
            "so a clean editorial serif quote sits safely below TikTok's Search bar and inside the 3:4 profile grid crop without touching her face.\n"
            "- Zero baked text, zero watermarks, zero social UI.")
            .arg(ctx.videoFormatLabel,
                 ctx.productImageFile,
                 ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary));
    }
    if (!ctx.propertyFragments.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Background & lighting cues: %1").arg(ctx.propertyFragments.trimmed());
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Seasonal & weather coherence: %1").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!ctx.productSummary.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Product-occasion & silhouette match: %1")
                   .arg(productStylingCoherenceInstruction(ctx.productSummary));
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildDelayedManRevealBeat1FramePrompt(
    const PromptContext &ctx, bool twoCameraViews)
{
    QString out = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n")
        + QStringLiteral(
        "Create ONE crisp, cinematic %1 luxury fashion-editorial photograph showing ONLY ONE handsome, "
        "charismatic high-status man (early 30s, impeccably tailored charcoal wool overcoat over sharp suit, "
        "refined watch, effortless old-money composure) standing/walking in an upscale light-colored marble "
        "luxury hotel lobby or refined European avenue.\n"
        "- STRICT SOLO OPENER (NON-NEGOTIABLE): NO woman in this frame yet — leave open breathing room on "
        "his right side where his partner will enter in the next beat.\n"
        "- Film-grade soft architectural lighting, natural depth of field, %2.\n"
        "- Zero embedded text, zero watermarks, zero logos.")
        .arg(ctx.videoFormatLabel,
             twoCameraViews
                 ? QStringLiteral("clean medium-full composition ready for 2 dynamic cinematic camera views")
                 : QStringLiteral("full-length editorial framing"));
    if (!ctx.propertyFragments.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Setting & lighting cues: %1").arg(ctx.propertyFragments.trimmed());
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Seasonal coherence: %1").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!ctx.outputImageFile.trimmed().isEmpty())
    {
        out += QStringLiteral(
            "\nSave the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(ctx.outputImageFile);
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildDelayedManRevealBeat1VideoPrompt(
    const PromptContext &ctx, bool twoCameraViews)
{
    Q_UNUSED(ctx);
    if (twoCameraViews)
    {
        return QStringLiteral(
            "Animate this exact handsome high-status man in the exact same luxury setting across 2 sharp "
            "cinematic camera views in 2 seconds: View 1 (0.0-1.0s) medium-wide tracking shot as he adjusts "
            "his cuff and glances expectantly toward the entrance; View 2 (1.0-2.0s) sleek three-quarter "
            "angle as he pauses waiting. Strictly solo man only — NO woman yet. Smooth 9:16 luxury cinema, "
            "zero text or watermarks. Audio: subtle footsteps and quiet luxury lobby ambience ONLY — "
            "strictly NO spoken voice, NO dialogue, NO narration, NO music.");
    }
    return QStringLiteral(
        "Smooth 2-second luxury editorial tracking shot of this exact handsome high-status man striding "
        "calmly through the exact same luxury marble lobby and looking warmly toward the side as someone "
        "approaches off-camera. Strictly solo man only in these opening 2 seconds. Zero text or watermarks. "
        "Audio: subtle footsteps and quiet luxury lobby ambience ONLY — strictly NO spoken voice, NO dialogue, "
        "NO narration, NO music.");
}

QString InspirationAdaptationMethod::buildDelayedManRevealBeat2FramePrompt(
    const PromptContext &ctx, const QString &manBeat1FrameFile)
{
    QString out = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n")
        + QStringLiteral(
        "Create ONE crisp, full-length %1 luxury couple editorial photograph anchored directly to '%2':\n"
        "- LOCKED CONTINUITY: Keep the EXACT SAME handsome high-status man, tailored coat, luxury setting, "
        "and lighting from '%2'.\n"
        "- DELAYED REVEAL SUBJECT: A radiant, tall, confident woman now stands/strides right beside him in a "
        "cohesive quiet-luxury outfit wearing OUR EXACT REAL PRODUCT from '%3'%4 prominently and accurately "
        "on her feet (exact silhouette, heel height, color, material, hardware).\n"
        "- Full-length head-to-floor framing so both their refined couple presence AND her exact Pradize "
        "footwear are razor-sharp and unmistakable.\n"
        "- Zero embedded text, zero watermarks.")
        .arg(ctx.videoFormatLabel,
             manBeat1FrameFile,
             ctx.productImageFile,
             ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary));
    if (!ctx.productSummary.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Product-occasion & silhouette match: %1")
                   .arg(productStylingCoherenceInstruction(ctx.productSummary));
    }
    if (!ctx.outputImageFile.trimmed().isEmpty())
    {
        out += QStringLiteral(
            "\nSave the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(ctx.outputImageFile);
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildDelayedManRevealBeat2VideoPrompt(const PromptContext &ctx)
{
    return QStringLiteral(
        "Smooth, high-fashion 9:16 cinematic continuation: the radiant woman wearing our exact Pradize "
        "footwear (%1) steps gracefully beside the handsome high-status man; he greets her with an admiring "
        "smile and offers his arm as the camera smoothly sweeps past her sharp heels and follows the "
        "high-status couple walking confidently forward together. Realistic stride, natural marble floor "
        "reflections, zero text or watermarks. Audio: crisp high-heel footsteps clicking on marble floor and "
        "subtle luxury lobby ambience ONLY — strictly NO spoken voice, NO dialogue, NO narration, NO music.")
        .arg(ctx.productSummary.isEmpty() ? QStringLiteral("exact catalog heels") : ctx.productSummary);
}

QString InspirationAdaptationMethod::buildGamingGlowUpUnderdressedFramePrompt(
    const PromptContext &ctx, const QString &manBeat1FrameFile)
{
    QString out = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n")
        + QStringLiteral(
        "Create ONE realistic, cinematic %1 story still anchored directly to '%2':\n"
        "- LOCKED SETTING & MAN: Keep the EXACT SAME handsome high-status man, tailored coat, and luxury "
        "marble hotel entrance from '%2'. He stops mid-step with a clear, polite surprised double-take.\n"
        "- OVERLY CASUAL / UNDERDRESSED ARRIVAL (FULLY CLOTHED, SAFE FOR ALL PLATFORMS): A pretty woman "
        "walks up to him wearing visibly underdressed, overly casual everyday loungewear — an oversized "
        "baggy grey hoodie, loose sweatpants, messy bun, and plain scuffed flat sneakers (completely modest, "
        "fully clothed — simply hilariously underdressed for a 5-star luxury hotel!).\n"
        "- Full-length framing showing the sharp contrast between his tailored luxury look and her overly "
        "casual outfit.\n"
        "- Zero embedded text, zero watermarks.")
        .arg(ctx.videoFormatLabel, manBeat1FrameFile);
    if (!ctx.outputImageFile.trimmed().isEmpty())
    {
        out += QStringLiteral(
            "\nSave the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(ctx.outputImageFile);
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildGamingGlowUpUnderdressedVideoPrompt(const PromptContext &ctx)
{
    Q_UNUSED(ctx);
    return QStringLiteral(
        "Short 2-second cinematic comedy-drama beat in 9:16: the overly casual woman in her baggy hoodie "
        "and sneakers walks up to the impeccably dressed high-status man in the luxury hotel lobby; he "
        "stops abruptly, glances from her sneakers up to her hoodie with unmistakable polite surprise, and "
        "freezes right before a dramatic style transformation. Natural expressions, zero text or watermarks. "
        "Audio: soft footsteps and subtle lobby ambience ONLY — strictly NO spoken voice, NO dialogue, "
        "NO narration, NO music.");
}

QString InspirationAdaptationMethod::buildGamingGlowUpTopModelFramePrompt(
    const PromptContext &ctx,
    const QString &underdressedFrameFile,
    const QString &outfitFile,
    const QString &outfitSummary,
    const QString &bagFile,
    const QString &bagSummary)
{
    QString garmentClause;
    if (!outfitFile.trimmed().isEmpty())
    {
        garmentClause = QStringLiteral(
            "wearing the EXACT luxury Pradize outfit from '%1'%2 paired seamlessly with ")
            .arg(outfitFile,
                 outfitSummary.trimmed().isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(outfitSummary.trimmed()));
    }
    else
    {
        garmentClause = QStringLiteral(
            "wearing a breathtaking runway-ready quiet-luxury tailored coat & evening midi dress paired with ");
    }
    QString bagClause;
    if (!bagFile.trimmed().isEmpty())
    {
        bagClause = QStringLiteral(
            "\n- Matching Pradize Bag/Clutch (NON-NEGOTIABLE): she effortlessly carries the EXACT Pradize evening "
            "bag/clutch shown in '%1'%2 in her free hand.")
            .arg(bagFile,
                 bagSummary.trimmed().isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(bagSummary.trimmed()));
    }
    QString out = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n")
        + QStringLiteral(
        "Create ONE jaw-dropping %1 luxury fashion transformation photograph anchored directly to '%2':\n"
        "- LOCKED IDENTITY & SETTING: Keep the EXACT SAME woman's face/identity, the EXACT SAME handsome "
        "high-status man, and the EXACT SAME luxury marble hotel lobby from '%2'.\n"
        "- TOP-MODEL GLOW-UP: The woman is now completely transformed from her casual hoodie into a "
        "supermodel-grade high-fashion icon — glossy styled hair, poised supermodel posture, %3"
        "OUR EXACT REAL PRADIZE FOOTWEAR from '%4'%5 prominently visible on her feet!%6\n"
        "- The handsome high-status man looks genuinely stunned and delighted, smiling warmly beside her "
        "as a magnetic high-status power couple.\n"
        "- Full-length head-to-floor editorial framing with crisp visibility of her outfit, bag, and heels.\n"
        "- Zero embedded text, zero watermarks (gaming UI overlays will be added deterministically in post).")
        .arg(ctx.videoFormatLabel,
             underdressedFrameFile,
             garmentClause,
             ctx.productImageFile,
             ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary),
             bagClause);
    if (!ctx.productSummary.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Product-occasion & silhouette match: %1")
                   .arg(productStylingCoherenceInstruction(ctx.productSummary));
    }
    if (!ctx.outputImageFile.trimmed().isEmpty())
    {
        out += QStringLiteral(
            "\nSave the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(ctx.outputImageFile);
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildGamingGlowUpTopModelVideoPrompt(const PromptContext &ctx)
{
    return QStringLiteral(
        "High-energy luxury runway continuation in 9:16: immediately after the magical style upgrade, the "
        "transformed woman strides forward like a top model in her tailored couture outfit and exact "
        "Pradize footwear (%1); the handsome high-status man smiles with admiration, takes her hand/arm, "
        "and the stunning power couple continues confidently down the marble luxury lobby while the camera "
        "captures her sharp heels clicking forward. Cinematic lighting, zero baked text or watermarks. "
        "Audio: crisp high-heel footsteps clicking on marble floor and subtle luxury lobby ambience ONLY — "
        "strictly NO spoken voice, NO dialogue, NO narration, NO music.")
        .arg(ctx.productSummary.isEmpty() ? QStringLiteral("exact catalog heels") : ctx.productSummary);
}

QString InspirationAdaptationMethod::buildTwoWomenSisterhoodFramePrompt(
    const PromptContext &ctx,
    const QString &secondProductFile,
    const QString &secondProductSummary)
{
    const QString secondClause = secondProductFile.trimmed().isEmpty()
        ? QStringLiteral("wearing complementary sleek quiet-luxury Pradize heels.")
        : QStringLiteral("wearing OUR EXACT SECOND REAL PRADIZE PRODUCT from '%1'%2.")
              .arg(secondProductFile,
                   secondProductSummary.trimmed().isEmpty()
                       ? QString{}
                       : QStringLiteral(" (%1)").arg(secondProductSummary.trimmed()));

    QString out = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n")
        + QStringLiteral(
        "Create ONE warm, aspirational %1 female-gaze fashion-editorial photograph featuring TWO stylish "
        "women together (best friends / sisterhood energy, mid-20s to early 30s, natural confident smiles, "
        "walking side-by-side or hype-checking each other's outfits in a bright luxury marble hotel lobby "
        "or sunlit Parisian-style city avenue):\n"
        "- Woman #1 wears a cohesive quiet-luxury outfit with OUR EXACT REAL PRODUCT from '%2'%3.\n"
        "- Woman #2 wears a complementary quiet-luxury outfit %4\n"
        "- Full-length head-to-floor framing showing BOTH women's joyful sisterhood bond AND both pairs of "
        "heels crisply on the floor.\n"
        "- Leave clean uncluttered architectural space in the top 25% of the frame for an editorial "
        "sisterhood quote overlay.\n"
        "- Zero embedded text, zero watermarks, zero social UI.")
        .arg(ctx.videoFormatLabel,
             ctx.productImageFile,
             ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary),
             secondClause);
    if (!ctx.propertyFragments.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Setting & lighting cues: %1").arg(ctx.propertyFragments.trimmed());
    }
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Seasonal coherence: %1").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!ctx.outputImageFile.trimmed().isEmpty())
    {
        out += QStringLiteral(
            "\nSave the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(ctx.outputImageFile);
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildTwoWomenSisterhoodVideoPrompt(const PromptContext &ctx)
{
    Q_UNUSED(ctx);
    return QStringLiteral(
        "Smooth, joyful 6-second 9:16 editorial tracking shot of these exact two stylish women walking "
        "side-by-side with genuine sisterhood warmth—sharing a knowing smile, adjusting a coat lapel, and "
        "striding confidently forward in perfect sync so both pairs of exact Pradize heels shine crisply "
        "with every step. Keep upper margin clean for an editorial quote. Zero text or watermarks. "
        "Audio: crisp synchronized high-heel footsteps clicking on the floor and subtle ambience ONLY — "
        "strictly NO spoken voice, NO dialogue, NO laughter audio, NO narration, NO music.");
}

QString InspirationAdaptationMethod::buildCareerTalkBeatFramePrompt(
    const PromptContext &ctx,
    int beatNumber,
    int totalBeats,
    const QString &jobTitle,
    const QString &careerOutfitBrief,
    const QString &previousFrameFile,
    const QString &garmentRefFile,
    const QString &garmentSummary)
{
    const QString anchorClause = previousFrameFile.trimmed().isEmpty()
        ? QStringLiteral(
              "Establish ONE charismatic, polished woman (late 20s-early 30s) photographed full-length in "
              "a bright upscale architectural luxury lobby or modern executive avenue, striding confidently "
              "toward camera with poised eye contact and a subtle confident smile (lips closed, silent).")
        : QStringLiteral(
              "LOCKED IDENTITY & SETTING CONTINUITY (NON-NEGOTIABLE): Use '%1' as the anchor — keep the "
              "EXACT SAME woman (same face, hair, body, charismatic executive poise), EXACT SAME luxury "
              "architectural setting, lighting, and camera distance so cutting between career looks every "
              "2 seconds feels like an instant seamless outfit transformation!")
              .arg(previousFrameFile);

    const QString garmentClause = garmentRefFile.trimmed().isEmpty()
        ? careerOutfitBrief
        : QStringLiteral("%1 — incorporate the exact Pradize garment silhouette/color from '%2'%3")
              .arg(careerOutfitBrief,
                   garmentRefFile,
                   garmentSummary.trimmed().isEmpty()
                       ? QString{}
                       : QStringLiteral(" (%1)").arg(garmentSummary.trimmed()));

    QString out = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n")
        + QStringLiteral(
        "Beat %1/%2 of a high-status women's career outfit transformation video — Career Title: %3.\n"
        "- %4\n"
        "- THIS career's Pradize power outfit (NON-NEGOTIABLE): %5\n"
        "- Footwear (NON-NEGOTIABLE): prominently feature OUR EXACT REAL PRADIZE FOOTWEAR from '%6'%7 "
        "cleanly on her feet.\n"
        "- Leave clean uncluttered upper 26% headroom above her head for pinned 'pradize.com' + '%3' title.\n"
        "- Zero embedded text, zero watermarks, zero logos.")
        .arg(beatNumber)
        .arg(totalBeats)
        .arg(jobTitle,
             anchorClause,
             garmentClause,
             ctx.productImageFile,
             ctx.productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(ctx.productSummary));
    if (!ctx.seasonalGuidance.trimmed().isEmpty())
    {
        out += QStringLiteral("\n- Seasonal coherence: %1").arg(ctx.seasonalGuidance.trimmed());
    }
    if (!ctx.outputImageFile.trimmed().isEmpty())
    {
        out += QStringLiteral(
            "\nSave the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(ctx.outputImageFile);
    }
    return out.trimmed();
}

QString InspirationAdaptationMethod::buildCareerTalkBeatVideoPrompt(
    const PromptContext &ctx,
    const QString &jobTitle,
    bool expressiveTalking)
{
    Q_UNUSED(ctx);
    return QStringLiteral(
        "Crisp 2-second 9:16 editorial motion beat: this exact woman %1 in her tailored %2 Pradize power "
        "outfit and heels, striding smoothly forward through the exact same luxury architectural lobby "
        "with executive confidence and fluid coat/fabric movement. Keep her face and shoes sharp and "
        "keep the top 24% uncluttered for title overlays. Zero baked text or watermarks. "
        "Audio: crisp rhythmic clicking of high heels on marble floor and subtle luxury lobby ambience "
        "ONLY — strictly NO spoken voice, NO talking, NO dialogue, NO narration, NO background music.")
        .arg(expressiveTalking
                 ? QStringLiteral("makes charismatic eye contact, smiles with poised executive confidence, and gestures gracefully toward camera while walking (mouth closed, silent — no talking)")
                 : QStringLiteral("strides confidently forward with commanding posture (mouth closed, silent)"),
             jobTitle);
}

QString InspirationAdaptationMethod::buildWinnerHybridRemixVideoPrompt(
    const PromptContext &ctx,
    const QString &remixMode,
    const QString &winnerProductSummary)
{
    if (remixMode == QLatin1String("fresh_hook_proven_body"))
    {
        return QStringLiteral(
            "High-retention 2.5-second 9:16 luxury editorial opening hook engineered to cut seamlessly into "
            "a proven viral heels video: dynamic close-to-full-length reveal of this exact chic woman in a "
            "quiet-luxury outfit stepping boldly forward in our exact Pradize footwear (%1), smooth tracking "
            "motion from frame 1 (zero freeze frames!), crisp marble reflections. Zero text or watermarks. "
            "Audio: crisp high-heel footsteps clicking on the floor and subtle ambience ONLY — strictly NO "
            "spoken voice, NO dialogue, NO narration, NO music.")
            .arg(ctx.productSummary.isEmpty() ? winnerProductSummary : ctx.productSummary);
    }
    return QStringLiteral(
        "High-impact 4.5-second 9:16 luxury editorial payoff continuation starting seamlessly from this "
        "exact boundary frame of our proven winning clip: elevate the energy with 3 crisp editorial camera "
        "angles showcasing our exact Pradize footwear (%1) — low-angle stride, graceful turn, and poised "
        "full-length silhouette finale. Smooth continuous motion, zero baked text or watermarks. "
        "Audio: crisp high-heel footsteps clicking on the floor and subtle ambience ONLY — strictly NO "
        "spoken voice, NO dialogue, NO narration, NO music.")
        .arg(ctx.productSummary.isEmpty() ? winnerProductSummary : ctx.productSummary);
}
