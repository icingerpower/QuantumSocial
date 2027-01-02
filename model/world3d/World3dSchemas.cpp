#include "World3dSchemas.h"

#include "model/storytelling/DramaDirection.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace World3d
{

namespace
{

QStringList toStringList(const QJsonArray &arr)
{
    QStringList out;
    out.reserve(arr.size());
    for (const QJsonValue &v : arr)
    {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty())
        {
            out << s;
        }
    }
    return out;
}

QJsonArray fromStringList(const QStringList &list)
{
    QJsonArray arr;
    for (const QString &s : list)
    {
        if (!s.trimmed().isEmpty())
        {
            arr.append(s.trimmed());
        }
    }
    return arr;
}

} // namespace

const QList<SocialNeedSpec> &socialNeeds()
{
    static const QList<SocialNeedSpec> kNeeds = {
        {
            QStringLiteral("significance"),
            QObject::tr("Significance (Primary)"),
            QStringLiteral("Primary"),
            QStringLiteral("Insignificance, humiliation"),
            QStringLiteral("Obscurity -> humiliation -> achievement"),
            QStringLiteral("Admiration"),
            QStringLiteral("Men: status seeking d=0.11 [B]"),
            QObject::tr(
                "Significance (Primary Social Need)\n"
                "• Underlying fear: Insignificance, humiliation\n"
                "• Emotional arc: Obscurity → humiliation → achievement\n"
                "• Reward: Admiration\n"
                "• Research note: Status seeking (d=0.11 [B])")
        },
        {
            QStringLiteral("approval"),
            QObject::tr("Approval (Primary)"),
            QStringLiteral("Primary"),
            QStringLiteral("Disapproval or rejection"),
            QStringLiteral("Self-doubt -> rejection -> self-expression"),
            QStringLiteral("Validation"),
            QStringLiteral("Partner retention: W d=0.20 [B]"),
            QObject::tr(
                "Approval (Primary Social Need)\n"
                "• Underlying fear: Disapproval or rejection\n"
                "• Emotional arc: Self-doubt → rejection → self-expression\n"
                "• Reward: Validation\n"
                "• Research note: Partner retention (W d=0.20 [B])")
        },
        {
            QStringLiteral("acceptance"),
            QObject::tr("Acceptance (Primary)"),
            QStringLiteral("Primary"),
            QStringLiteral("Exclusion or alienation"),
            QStringLiteral("Isolation -> exclusion -> connection"),
            QStringLiteral("Belonging"),
            QStringLiteral("Affiliation: W d=0.45 [A]; exclusion: W d=0.18 [B]"),
            QObject::tr(
                "Acceptance (Primary Social Need)\n"
                "• Underlying fear: Exclusion or alienation\n"
                "• Emotional arc: Isolation → exclusion → connection\n"
                "• Reward: Belonging\n"
                "• Research note: Affiliation (W d=0.45 [A]), exclusion (W d=0.18 [B])")
        },
        {
            QStringLiteral("intelligence"),
            QObject::tr("Intelligence (Secondary)"),
            QStringLiteral("Secondary"),
            QStringLiteral("Appearing stupid or incompetent"),
            QStringLiteral("Underestimation -> ridicule -> ingenuity"),
            QStringLiteral("Recognition"),
            QString{},
            QObject::tr(
                "Intelligence (Secondary Social Need)\n"
                "• Underlying fear: Appearing stupid or incompetent\n"
                "• Emotional arc: Underestimation → ridicule → ingenuity\n"
                "• Reward: Recognition")
        },
        {
            QStringLiteral("pity"),
            QObject::tr("Pity (Secondary)"),
            QStringLiteral("Secondary"),
            QStringLiteral("Suffering ignored or disbelieved"),
            QStringLiteral("Suffering -> injustice -> truth revealed"),
            QStringLiteral("Vindication"),
            QString{},
            QObject::tr(
                "Pity (Secondary Social Need)\n"
                "• Underlying fear: Suffering ignored or disbelieved\n"
                "• Emotional arc: Suffering → injustice → truth revealed\n"
                "• Reward: Vindication")
        },
        {
            QStringLiteral("strength"),
            QObject::tr("Strength (Secondary)"),
            QStringLiteral("Secondary"),
            QStringLiteral("Weakness or disrespect"),
            QStringLiteral("Powerlessness -> comeback"),
            QStringLiteral("Empowerment"),
            QString{},
            QObject::tr(
                "Strength (Secondary Social Need)\n"
                "• Underlying fear: Weakness or disrespect\n"
                "• Emotional arc: Powerlessness → comeback\n"
                "• Reward: Empowerment")
        }
    };
    return kNeeds;
}

const SocialNeedSpec &socialNeedById(const QString &id)
{
    const QString low = id.trimmed().toLower();
    for (const auto &spec : socialNeeds())
    {
        if (spec.id == low)
        {
            return spec;
        }
    }
    return socialNeeds().first();
}

const QList<NarrativeMechanismSpec> &narrativeMechanisms()
{
    static const QList<NarrativeMechanismSpec> kMechanisms = {
        {
            QStringLiteral("revenge"),
            QObject::tr("Revenge"),
            QStringLiteral("A wronged character obtains justice."),
            QStringLiteral("Strength, significance, pity"),
            QStringLiteral("Test nonviolent vindication."),
            QObject::tr(
                "Revenge\n"
                "• How it drives engagement: A wronged character obtains justice.\n"
                "• Primary needs: Strength, significance, pity\n"
                "• Female-audience angle: Test nonviolent vindication.")
        },
        {
            QStringLiteral("hidden_identity"),
            QObject::tr("Hidden identity"),
            QStringLiteral("Hidden power or ability is exposed."),
            QStringLiteral("Significance, intelligence, strength"),
            QStringLiteral("Hidden talent or influence."),
            QObject::tr(
                "Hidden identity\n"
                "• How it drives engagement: Hidden power or ability is exposed.\n"
                "• Primary needs: Significance, intelligence, strength\n"
                "• Female-audience angle: Hidden talent or influence.")
        },
        {
            QStringLiteral("status_reversal"),
            QObject::tr("Status reversal"),
            QStringLiteral("The underestimated person rises."),
            QStringLiteral("Significance, strength, approval"),
            QStringLiteral("Respect earned through ability."),
            QObject::tr(
                "Status reversal\n"
                "• How it drives engagement: The underestimated person rises.\n"
                "• Primary needs: Significance, strength, approval\n"
                "• Female-audience angle: Respect earned through ability.")
        },
        {
            QStringLiteral("injustice"),
            QObject::tr("Injustice"),
            QStringLiteral("Unfair treatment inspires empathy."),
            QStringLiteral("Pity, strength, acceptance"),
            QStringLiteral("Betrayal or unjust exclusion."),
            QObject::tr(
                "Injustice\n"
                "• How it drives engagement: Unfair treatment inspires empathy.\n"
                "• Primary needs: Pity, strength, acceptance\n"
                "• Female-audience angle: Betrayal or unjust exclusion.")
        },
        {
            QStringLiteral("forbidden_desire"),
            QObject::tr("Forbidden desire"),
            QStringLiteral("A desired goal faces an obstacle."),
            QStringLiteral("Approval, acceptance, significance"),
            QStringLiteral("Obstacles to meaningful intimacy."),
            QObject::tr(
                "Forbidden desire\n"
                "• How it drives engagement: A desired goal faces an obstacle.\n"
                "• Primary needs: Approval, acceptance, significance\n"
                "• Female-audience angle: Obstacles to meaningful intimacy.")
        },
        {
            QStringLiteral("secret_revelation"),
            QObject::tr("Secret revelation"),
            QStringLiteral("New truth reframes events."),
            QStringLiteral("Intelligence, significance, pity"),
            QStringLiteral("A secret reshapes a relationship."),
            QObject::tr(
                "Secret revelation\n"
                "• How it drives engagement: New truth reframes events.\n"
                "• Primary needs: Intelligence, significance, pity\n"
                "• Female-audience angle: A secret reshapes a relationship.")
        },
        {
            QStringLiteral("social_recognition"),
            QObject::tr("Social recognition"),
            QStringLiteral("The character earns respect."),
            QStringLiteral("Significance, approval, acceptance"),
            QStringLiteral("Recognition of merit."),
            QObject::tr(
                "Social recognition\n"
                "• How it drives engagement: The character earns respect.\n"
                "• Primary needs: Significance, approval, acceptance\n"
                "• Female-audience angle: Recognition of merit.")
        },
        {
            QStringLiteral("cliffhanger"),
            QObject::tr("Cliffhanger"),
            QStringLiteral("A crucial question remains open."),
            QStringLiteral("Any need; sustains tension"),
            QStringLiteral("Unresolved emotional stakes."),
            QObject::tr(
                "Cliffhanger\n"
                "• How it drives engagement: A crucial question remains open.\n"
                "• Primary needs: Any need; sustains tension\n"
                "• Female-audience angle: Unresolved emotional stakes.")
        }
    };
    return kMechanisms;
}

const NarrativeMechanismSpec &narrativeMechanismById(const QString &id)
{
    const QString low = id.trimmed().toLower();
    for (const auto &spec : narrativeMechanisms())
    {
        if (spec.id == low)
        {
            return spec;
        }
    }
    return narrativeMechanisms().first();
}

const QList<StyleSpec> &styles()
{
    static const QList<StyleSpec> kStyles = {
        {
            QStringLiteral("realistic"),
            QObject::tr("Realistic"),
            QObject::tr("Photorealistic cinematic drama: PBR lighting in 3D pass, live-action cinema frames and video in Step 7."),
            QStringLiteral("PBR cinematic realistic lighting, soft three-point drama key light, natural proportions, filmic tone mapping"),
            QStringLiteral("photorealistic live-action 35mm cinema still, natural skin texture, shallow depth of field, realistic fabrics and lighting"),
            QStringLiteral("photorealistic live-action cinematic drama, natural subtle human expressions, smooth film camera")
        },
        {
            QStringLiteral("manga"),
            QObject::tr("Manga"),
            QObject::tr("High-contrast Japanese manga / anime aesthetic: crisp ink outlines + cel lighting in 3D pass and Step 7."),
            QStringLiteral("Japanese manga / anime cel-shaded 3D look with crisp dark Freestyle ink line-art outlines and dramatic high-contrast rim light"),
            QStringLiteral("high-detail Japanese manga / prestige anime film still, crisp ink linework, expressive eyes, dramatic cel shading, cinematic composition"),
            QStringLiteral("high-budget Japanese anime / manga drama animation, crisp ink outlines, expressive emotional micro-movements")
        },
        {
            QStringLiteral("cartoon"),
            QObject::tr("Cartoon"),
            QObject::tr("Stylized 3D animated feature / cartoon look: vibrant warm palette and clean stylized shading in 3D pass and Step 7."),
            QStringLiteral("stylized 3D animated feature cartoon shading, vibrant warm color palette, clean softened silhouettes, expressive staging"),
            QStringLiteral("polished stylized 3D animated feature cartoon film still, rich warm lighting, expressive character faces, clean stylized textures"),
            QStringLiteral("polished 3D animated cartoon feature motion, lively expressive faces, smooth stylized animation")
        }
    };
    return kStyles;
}

const StyleSpec &styleById(const QString &id)
{
    const QString low = id.trimmed().toLower();
    for (const auto &spec : styles())
    {
        if (spec.id == low)
        {
            return spec;
        }
    }
    return styles().first();
}

const QList<VoiceOption> &voiceOptions()
{
    static const QList<VoiceOption> kVoices = {
        {QStringLiteral("af_heart"),    QStringLiteral("Heart (US Female — warm heroine)"),       QStringLiteral("en-us"), QStringLiteral("female"), QStringLiteral("warm expressive heroine")},
        {QStringLiteral("af_bella"),    QStringLiteral("Bella (US Female — poised rival)"),       QStringLiteral("en-us"), QStringLiteral("female"), QStringLiteral("poised sharp")},
        {QStringLiteral("af_sarah"),    QStringLiteral("Sarah (US Female — calm confidante)"),    QStringLiteral("en-us"), QStringLiteral("female"), QStringLiteral("calm clear")},
        {QStringLiteral("af_nova"),     QStringLiteral("Nova (US Female — bold modern)"),         QStringLiteral("en-us"), QStringLiteral("female"), QStringLiteral("confident modern")},
        {QStringLiteral("af_jessica"),  QStringLiteral("Jessica (US Female — crisp executive)"),  QStringLiteral("en-us"), QStringLiteral("female"), QStringLiteral("crisp executive")},
        {QStringLiteral("af_nicole"),   QStringLiteral("Nicole (US Female — soft intimate)"),     QStringLiteral("en-us"), QStringLiteral("female"), QStringLiteral("soft empathetic")},
        {QStringLiteral("af_sky"),      QStringLiteral("Sky (US Female — young bright)"),         QStringLiteral("en-us"), QStringLiteral("female"), QStringLiteral("young bright")},
        {QStringLiteral("bf_emma"),     QStringLiteral("Emma (UK Female — refined elegant)"),     QStringLiteral("en-gb"), QStringLiteral("female"), QStringLiteral("refined elegant")},
        {QStringLiteral("bf_alice"),    QStringLiteral("Alice (UK Female — composed)"),           QStringLiteral("en-gb"), QStringLiteral("female"), QStringLiteral("composed authoritative")},
        {QStringLiteral("bf_isabella"), QStringLiteral("Isabella (UK Female — aristocratic)"),    QStringLiteral("en-gb"), QStringLiteral("female"), QStringLiteral("aristocratic cool")},
        {QStringLiteral("bf_lily"),     QStringLiteral("Lily (UK Female — young gentle)"),        QStringLiteral("en-gb"), QStringLiteral("female"), QStringLiteral("young gentle")},
        {QStringLiteral("am_michael"),  QStringLiteral("Michael (US Male — grounded lead)"),      QStringLiteral("en-us"), QStringLiteral("male"),   QStringLiteral("grounded warm lead")},
        {QStringLiteral("am_adam"),     QStringLiteral("Adam (US Male — deep authoritative)"),    QStringLiteral("en-us"), QStringLiteral("male"),   QStringLiteral("deep authoritative")},
        {QStringLiteral("am_eric"),     QStringLiteral("Eric (US Male — sharp antagonist)"),      QStringLiteral("en-us"), QStringLiteral("male"),   QStringLiteral("sharp cutting")},
        {QStringLiteral("am_liam"),     QStringLiteral("Liam (US Male — sincere ally)"),          QStringLiteral("en-us"), QStringLiteral("male"),   QStringLiteral("sincere friendly")},
        {QStringLiteral("am_onyx"),     QStringLiteral("Onyx (US Male — low resonant)"),          QStringLiteral("en-us"), QStringLiteral("male"),   QStringLiteral("low resonant")},
        {QStringLiteral("am_fenrir"),   QStringLiteral("Fenrir (US Male — commanding)"),          QStringLiteral("en-us"), QStringLiteral("male"),   QStringLiteral("commanding stern")},
        {QStringLiteral("am_puck"),     QStringLiteral("Puck (US Male — young energetic)"),       QStringLiteral("en-us"), QStringLiteral("male"),   QStringLiteral("young energetic")},
        {QStringLiteral("bm_george"),   QStringLiteral("George (UK Male — distinguished)"),       QStringLiteral("en-gb"), QStringLiteral("male"),   QStringLiteral("distinguished senior")},
        {QStringLiteral("bm_daniel"),   QStringLiteral("Daniel (UK Male — smooth poised)"),       QStringLiteral("en-gb"), QStringLiteral("male"),   QStringLiteral("smooth poised")},
        {QStringLiteral("bm_lewis"),    QStringLiteral("Lewis (UK Male — measured)"),             QStringLiteral("en-gb"), QStringLiteral("male"),   QStringLiteral("measured calm")},
        {QStringLiteral("bm_fable"),    QStringLiteral("Fable (UK Male — young expressive)"),     QStringLiteral("en-gb"), QStringLiteral("male"),   QStringLiteral("young expressive")}
    };
    return kVoices;
}

const VoiceOption &voiceOptionById(const QString &voiceId)
{
    const QString low = voiceId.trimmed().toLower();
    for (const auto &v : voiceOptions())
    {
        if (v.voiceId == low)
        {
            return v;
        }
    }
    return voiceOptions().first();
}

void assignLockedCharacterVoices(QList<World3dCharacter> &characters)
{
    QSet<QString> usedVoices;
    for (const auto &ch : characters)
    {
        if (!ch.voiceId.trimmed().isEmpty())
        {
            usedVoices.insert(ch.voiceId.trimmed().toLower());
        }
    }

    const auto &catalog = voiceOptions();
    for (auto &ch : characters)
    {
        if (!ch.voiceId.trimmed().isEmpty())
        {
            const auto &opt = voiceOptionById(ch.voiceId);
            if (opt.voiceId == ch.voiceId.trimmed().toLower())
            {
                ch.voiceLang = opt.lang;
            }
            continue;
        }

        const QString g = ch.gender.trimmed().toLower();
        const bool wantMale = (g == QLatin1String("male") || g == QLatin1String("m")
                               || g.contains(QLatin1String("man")) || g.contains(QLatin1String("boy")));
        const QString targetGender = wantMale ? QStringLiteral("male") : QStringLiteral("female");
        const bool wantYoung = ch.ageGroup.trimmed().toLower().contains(QLatin1String("young"))
                               || ch.ageGroup.trimmed().toLower().contains(QLatin1String("child"));

        const VoiceOption *picked = nullptr;
        // Prefer matching gender + unused + young hint
        if (wantYoung)
        {
            for (const auto &opt : catalog)
            {
                if (opt.gender == targetGender && !usedVoices.contains(opt.voiceId)
                    && opt.tone.contains(QLatin1String("young")))
                {
                    picked = &opt;
                    break;
                }
            }
        }
        if (!picked)
        {
            for (const auto &opt : catalog)
            {
                if (opt.gender == targetGender && !usedVoices.contains(opt.voiceId))
                {
                    picked = &opt;
                    break;
                }
            }
        }
        if (!picked)
        {
            // Fallback: reuse gender match with slightly distinct pitch so voices remain distinguishable
            for (const auto &opt : catalog)
            {
                if (opt.gender == targetGender)
                {
                    picked = &opt;
                    break;
                }
            }
            ch.voicePitch = 1.0 + 0.04 * (usedVoices.size() % 3 + 1);
        }
        if (!picked)
        {
            picked = &catalog.first();
        }
        ch.voiceId = picked->voiceId;
        ch.voiceLang = picked->lang;
        usedVoices.insert(ch.voiceId);
    }
}

QString buildLockedVoiceProfile(const World3dCharacter &character)
{
    const VoiceOption &opt = voiceOptionById(character.voiceId);
    const QString g = character.gender.trimmed().toLower();
    const bool isMale = (g == QLatin1String("male") || g == QLatin1String("m")
                         || g.contains(QLatin1String("man")) || g.contains(QLatin1String("boy"))
                         || opt.gender == QLatin1String("male"));
    const QString ageLow = character.ageGroup.trimmed().toLower();
    const bool isYoung = ageLow.contains(QLatin1String("young")) || ageLow.contains(QLatin1String("child"))
                         || opt.tone.contains(QLatin1String("young"));
    const bool isSenior = ageLow.contains(QLatin1String("senior")) || ageLow.contains(QLatin1String("older"))
                          || ageLow.contains(QLatin1String("elder"));
    const bool isBritish = character.voiceLang.trimmed().toLower().startsWith(QLatin1String("en-gb"))
                           || opt.lang == QLatin1String("en-gb");

    const QString ageLabel = isYoung ? QStringLiteral("23-year-old")
        : (isSenior ? QStringLiteral("60-year-old") : QStringLiteral("35-year-old"));
    const QString accent = isBritish ? QStringLiteral("British") : QStringLiteral("American");
    const QString reg = isMale
        ? (isYoung ? QStringLiteral("male tenor") : QStringLiteral("male baritone"))
        : (isYoung ? QStringLiteral("female mezzo-soprano") : QStringLiteral("female alto"));
    const QString toneDesc = opt.tone.trimmed().isEmpty()
        ? (character.role == QLatin1String("antagonist")
               ? QStringLiteral("sharp condescending authority")
               : QStringLiteral("grounded expressive poise"))
        : opt.tone.trimmed();
    const QString who = character.name.trimmed().isEmpty() ? character.id : character.name.trimmed();

    return QStringLiteral(
        "LOCKED VOICE PROFILE for %1 (keep identical across every cut): %2 %3 %4, %5 tone, "
        "clear natural cinematic English diction, steady resonant pitch, dry quiet room acoustics, NO background music.")
        .arg(who, ageLabel, accent, reg, toneDesc);
}

QString normalizeClipType(const QString &raw)
{
    const QString s = raw.trimmed().toLower();
    if (s.contains(QLatin1String("dialog")) || s.contains(QLatin1String("spoken"))
        || s.contains(QLatin1String("narrat")) || s.contains(QLatin1String("speech")))
    {
        return QStringLiteral("dialogue");
    }
    if (s.contains(QLatin1String("emotion")) || s.contains(QLatin1String("reaction")))
    {
        return QStringLiteral("silent_emotion");
    }
    if (s.contains(QLatin1String("env")) || s.contains(QLatin1String("product"))
        || s.contains(QLatin1String("detail")) || s.contains(QLatin1String("shoe"))
        || s.contains(QLatin1String("upgrade")))
    {
        return QStringLiteral("env_product");
    }
    if (s.contains(QLatin1String("action")) || s.contains(QLatin1String("movement"))
        || s.contains(QLatin1String("other")))
    {
        return QStringLiteral("other_action");
    }
    return QStringLiteral("dialogue");
}

QString clipTypeDisplayLabel(const QString &clipType)
{
    const QString t = normalizeClipType(clipType);
    if (t == QLatin1String("dialogue")) return QObject::tr("Spoken dialogue / narration");
    if (t == QLatin1String("silent_emotion")) return QObject::tr("Silent emotional reaction");
    if (t == QLatin1String("env_product")) return QObject::tr("Environment / product detail");
    return QObject::tr("Other silent action");
}

void clipTypeDurationBounds(const QString &clipType, double *outMinSec, double *outMaxSec)
{
    const QString t = normalizeClipType(clipType);
    double mn = 2.0;
    double mx = 5.0;
    if (t == QLatin1String("silent_emotion"))
    {
        mn = 1.0;
        mx = 3.0;
    }
    else if (t == QLatin1String("env_product"))
    {
        mn = 1.0;
        mx = 3.0;
    }
    else if (t == QLatin1String("other_action"))
    {
        mn = 1.0;
        mx = 3.0;
    }
    if (outMinSec) *outMinSec = mn;
    if (outMaxSec) *outMaxSec = mx;
}

void clampSilentSceneDuration(World3dScene &scene)
{
    const QString t = normalizeClipType(scene.clipType);
    if (t == QLatin1String("dialogue"))
    {
        return;
    }
    double mn = 1.0, mx = 3.0;
    clipTypeDurationBounds(t, &mn, &mx);
    scene.targetDurationSec = qBound(mn, scene.targetDurationSec, mx);
}

QString World3dConfig::defaultOpeningIdea()
{
    return QStringLiteral(
        "Open with a credible ultimatum already in progress. Make the cost of refusing clear in five seconds. "
        "In the first 15 seconds show who risks what and one personal reason the hero cannot walk away. "
        "Let us understand what the opponent gains. Use concrete details and natural, short lines.\n\n"
        "Make the threatened loss attack the selected social need. Carry out a threat early. In each part, "
        "alternate mounting costs with real reasons for hope. Let a guide, ally or discovery give the hero "
        "a plan. Show the hero risk something to act on it. End each unfinished part on a decision or discovery "
        "that changes what is possible. Earn the selected narrative payoff by resolving the original danger.");
}

bool World3dConfig::hasCustomOpeningIdea() const
{
    const QString trimmed = openingIdea.trimmed();
    return !trimmed.isEmpty() && trimmed != defaultOpeningIdea().trimmed();
}

QJsonObject World3dConfig::toJson() const
{
    return QJsonObject{
        {QStringLiteral("idea"), idea},
        {QStringLiteral("openingIdea"), openingIdea},
        {QStringLiteral("socialNeedId"), socialNeedId},
        {QStringLiteral("narrativeMechanismId"), narrativeMechanismId},
        {QStringLiteral("sourceStoryTemplateId"), sourceStoryTemplateId},
        {QStringLiteral("sourceStoryTemplateName"), sourceStoryTemplateName},
        {QStringLiteral("storyTemplateDnaBrief"), storyTemplateDnaBrief},
        {QStringLiteral("sourceTemplateDurationSec"), sourceTemplateDurationSec},
        {QStringLiteral("targetDurationSec"), targetDurationSec},
        {QStringLiteral("totalParts"), totalParts},
        {QStringLiteral("numberOfBegins"), numberOfBegins},
        {QStringLiteral("minSecBegin"), minSecBegin},
        {QStringLiteral("enableFlashForwardBegins"), enableFlashForwardBegins},
        {QStringLiteral("intenseSceneVersions"), intenseSceneVersions},
        {QStringLiteral("dialoguePct"), dialoguePct},
        {QStringLiteral("silentEmotionPct"), silentEmotionPct},
        {QStringLiteral("environmentDetailPct"), environmentDetailPct},
        {QStringLiteral("otherActionPct"), otherActionPct},
        {QStringLiteral("scriptCliName"), scriptCliName},
        {QStringLiteral("sceneBreakdownCliName"), sceneBreakdownCliName},
        {QStringLiteral("reviewCliName"), reviewCliName},
        {QStringLiteral("threeDGenCliName"), threeDGenCliName},
        {QStringLiteral("imageRegenCliName"), imageRegenCliName},
        {QStringLiteral("qaCliName"), qaCliName},
        {QStringLiteral("policyFallbackCliName"), policyFallbackCliName},
        {QStringLiteral("videoGeneratorIds"), fromStringList(videoGeneratorIds)},
        {QStringLiteral("preferredFaceVideoGeneratorId"), preferredFaceVideoGeneratorId},
        {QStringLiteral("threeDOnly"), effectiveThreeDOnly()},
        {QStringLiteral("reviewStage"), reviewStage},
        {QStringLiteral("humanValidate3dFirst"), humanValidate3dFirst},
        {QStringLiteral("useNativeFlowAudio"), useNativeFlowAudio},
        {QStringLiteral("addSubtitles"), addSubtitles},
        {QStringLiteral("styleId"), styleId},
        {QStringLiteral("fashionUpgradeEnabled"), fashionUpgradeEnabled},
        {QStringLiteral("selectedProductIds"), fromStringList(selectedProductIds)},
        {QStringLiteral("showPradizePrice"), showPradizePrice},
        {QStringLiteral("pradizeDomain"), pradizeDomain},
        {QStringLiteral("imageRetryLimit"), imageRetryLimit},
        {QStringLiteral("videoRetryLimit"), videoRetryLimit},
        {QStringLiteral("extraWarningTakes"), extraWarningTakes},
        {QStringLiteral("policyFallbackAfterAttempts"), policyFallbackAfterAttempts},
        {QStringLiteral("totalRetryAfterTweakLimit"), totalRetryAfterTweakLimit},
        {QStringLiteral("maxScriptReviewRounds"), maxScriptReviewRounds},
        {QStringLiteral("maxSceneReviewRounds"), maxSceneReviewRounds}
    };
}

World3dConfig World3dConfig::fromJson(const QJsonObject &obj)
{
    World3dConfig c;
    c.idea = obj.value(QStringLiteral("idea")).toString();
    c.openingIdea = obj.value(QStringLiteral("openingIdea")).toString(c.openingIdea);
    c.socialNeedId = obj.value(QStringLiteral("socialNeedId")).toString(QStringLiteral("significance"));
    c.narrativeMechanismId = obj.value(QStringLiteral("narrativeMechanismId")).toString(QStringLiteral("status_reversal"));
    c.sourceStoryTemplateId = obj.value(QStringLiteral("sourceStoryTemplateId")).toString().trimmed();
    c.sourceStoryTemplateName = obj.value(QStringLiteral("sourceStoryTemplateName")).toString().trimmed();
    c.storyTemplateDnaBrief = obj.value(QStringLiteral("storyTemplateDnaBrief")).toString().trimmed();
    c.sourceTemplateDurationSec = qMax(0, obj.value(QStringLiteral("sourceTemplateDurationSec")).toInt(0));
    const int minDur = c.minTargetDurationSec();
    c.targetDurationSec = qMax(minDur, obj.value(QStringLiteral("targetDurationSec")).toInt(minDur));
    c.totalParts = qBound(1, obj.value(QStringLiteral("totalParts")).toInt(1), 60);
    c.numberOfBegins = qBound(1, obj.value(QStringLiteral("numberOfBegins")).toInt(1), 12);
    c.minSecBegin = qBound(3, obj.value(QStringLiteral("minSecBegin")).toInt(10), 60);
    c.enableFlashForwardBegins = obj.value(QStringLiteral("enableFlashForwardBegins")).toBool(false);
    c.intenseSceneVersions = qBound(1, obj.value(QStringLiteral("intenseSceneVersions")).toInt(1), 4);
    c.dialoguePct = obj.value(QStringLiteral("dialoguePct")).toInt(c.dialoguePct);
    c.silentEmotionPct = obj.value(QStringLiteral("silentEmotionPct")).toInt(c.silentEmotionPct);
    c.environmentDetailPct = obj.value(QStringLiteral("environmentDetailPct")).toInt(c.environmentDetailPct);
    c.otherActionPct = obj.value(QStringLiteral("otherActionPct")).toInt(c.otherActionPct);
    c.scriptCliName = obj.value(QStringLiteral("scriptCliName")).toString();
    c.sceneBreakdownCliName = obj.value(QStringLiteral("sceneBreakdownCliName")).toString();
    c.reviewCliName = obj.value(QStringLiteral("reviewCliName")).toString();
    c.threeDGenCliName = obj.value(QStringLiteral("threeDGenCliName")).toString();
    c.imageRegenCliName = obj.value(QStringLiteral("imageRegenCliName")).toString();
    c.qaCliName = obj.value(QStringLiteral("qaCliName")).toString();
    c.policyFallbackCliName = obj.contains(QStringLiteral("policyFallbackCliName"))
        ? obj.value(QStringLiteral("policyFallbackCliName")).toString()
        : QStringLiteral("Grok");
    c.videoGeneratorIds = toStringList(obj.value(QStringLiteral("videoGeneratorIds")).toArray());
    c.preferredFaceVideoGeneratorId = obj.contains(QStringLiteral("preferredFaceVideoGeneratorId"))
        ? obj.value(QStringLiteral("preferredFaceVideoGeneratorId")).toString().trimmed()
        : QStringLiteral("grok-cli");
    c.styleId = obj.value(QStringLiteral("styleId")).toString(QStringLiteral("realistic"));
    c.reviewStage = obj.value(QStringLiteral("reviewStage")).toBool(c.reviewStage);
    c.humanValidate3dFirst = obj.value(QStringLiteral("humanValidate3dFirst")).toBool(c.humanValidate3dFirst);
    c.useNativeFlowAudio = obj.value(QStringLiteral("useNativeFlowAudio")).toBool(true);
    c.threeDOnly = (c.styleId.trimmed().toLower() != QLatin1String("realistic"))
        ? true
        : obj.value(QStringLiteral("threeDOnly")).toBool(false);
    c.addSubtitles = obj.value(QStringLiteral("addSubtitles")).toBool(true);
    c.fashionUpgradeEnabled = obj.value(QStringLiteral("fashionUpgradeEnabled")).toBool(false);
    c.selectedProductIds = toStringList(obj.value(QStringLiteral("selectedProductIds")).toArray());
    c.showPradizePrice = obj.value(QStringLiteral("showPradizePrice")).toBool(false);
    c.pradizeDomain = obj.value(QStringLiteral("pradizeDomain")).toString(QStringLiteral("pradize.com"));
    if (c.pradizeDomain.trimmed().isEmpty())
    {
        c.pradizeDomain = QStringLiteral("pradize.com");
    }
    c.imageRetryLimit = qMax(1, obj.value(QStringLiteral("imageRetryLimit")).toInt(2));
    c.videoRetryLimit = qMax(1, obj.value(QStringLiteral("videoRetryLimit")).toInt(3));
    c.extraWarningTakes = qBound(0, obj.value(QStringLiteral("extraWarningTakes")).toInt(1), 2);
    c.policyFallbackAfterAttempts = qBound(1, obj.value(QStringLiteral("policyFallbackAfterAttempts")).toInt(2), 10);
    c.totalRetryAfterTweakLimit = qMax(0, obj.value(QStringLiteral("totalRetryAfterTweakLimit")).toInt(15));
    c.maxScriptReviewRounds = qBound(1, obj.value(QStringLiteral("maxScriptReviewRounds")).toInt(5), 10);
    c.maxSceneReviewRounds = qBound(1, obj.value(QStringLiteral("maxSceneReviewRounds")).toInt(4), 10);
    return c;
}

QJsonObject World3dCharacter::toJson() const
{
    return QJsonObject{
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), name},
        {QStringLiteral("role"), role},
        {QStringLiteral("gender"), gender},
        {QStringLiteral("ageGroup"), ageGroup},
        {QStringLiteral("appearance"), appearance},
        {QStringLiteral("baseOutfit"), baseOutfit},
        {QStringLiteral("outfitStates"), fromStringList(outfitStates)},
        {QStringLiteral("voiceId"), voiceId},
        {QStringLiteral("voiceLang"), voiceLang},
        {QStringLiteral("voicePitch"), voicePitch},
        {QStringLiteral("voiceSpeed"), voiceSpeed},
        {QStringLiteral("primaryColorHex"), primaryColorHex},
        {QStringLiteral("accentColorHex"), accentColorHex},
        {QStringLiteral("heightMeters"), heightMeters},
        {QStringLiteral("referenceImagePath"), referenceImagePath}
    };
}

World3dCharacter World3dCharacter::fromJson(const QJsonObject &obj)
{
    World3dCharacter ch;
    ch.id = obj.value(QStringLiteral("id")).toString().trimmed();
    ch.name = obj.value(QStringLiteral("name")).toString().trimmed();
    if (ch.id.isEmpty() && !ch.name.isEmpty())
    {
        ch.id = ch.name.toLower().replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("_"));
    }
    ch.role = obj.value(QStringLiteral("role")).toString(QStringLiteral("supporting")).trimmed();
    ch.gender = obj.value(QStringLiteral("gender")).toString(QStringLiteral("female")).trimmed();
    ch.ageGroup = obj.value(QStringLiteral("ageGroup")).toString(QStringLiteral("adult")).trimmed();
    ch.appearance = obj.value(QStringLiteral("appearance")).toString().trimmed();
    ch.baseOutfit = obj.value(QStringLiteral("baseOutfit")).toString().trimmed();
    ch.outfitStates = toStringList(obj.value(QStringLiteral("outfitStates")).toArray());
    ch.voiceId = obj.value(QStringLiteral("voiceId")).toString().trimmed();
    ch.voiceLang = obj.value(QStringLiteral("voiceLang")).toString(QStringLiteral("en-us")).trimmed();
    ch.voicePitch = qBound(0.75, obj.value(QStringLiteral("voicePitch")).toDouble(1.0), 1.35);
    ch.voiceSpeed = qBound(0.8, obj.value(QStringLiteral("voiceSpeed")).toDouble(1.0), 1.25);
    ch.primaryColorHex = obj.value(QStringLiteral("primaryColorHex")).toString(QStringLiteral("#3b4a6b"));
    ch.accentColorHex = obj.value(QStringLiteral("accentColorHex")).toString(QStringLiteral("#c8a96a"));
    ch.heightMeters = qBound(1.2, obj.value(QStringLiteral("heightMeters")).toDouble(1.68), 2.1);
    ch.referenceImagePath = obj.value(QStringLiteral("referenceImagePath")).toString().trimmed();
    return ch;
}

QJsonObject World3dLocation::toJson() const
{
    return QJsonObject{
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), name},
        {QStringLiteral("description"), description},
        {QStringLiteral("lightingMood"), lightingMood},
        {QStringLiteral("floorColorHex"), floorColorHex},
        {QStringLiteral("wallColorHex"), wallColorHex},
        {QStringLiteral("keyProps"), fromStringList(keyProps)}
    };
}

World3dLocation World3dLocation::fromJson(const QJsonObject &obj)
{
    World3dLocation loc;
    loc.id = obj.value(QStringLiteral("id")).toString().trimmed();
    loc.name = obj.value(QStringLiteral("name")).toString().trimmed();
    if (loc.id.isEmpty() && !loc.name.isEmpty())
    {
        loc.id = loc.name.toLower().replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("_"));
    }
    loc.description = obj.value(QStringLiteral("description")).toString().trimmed();
    loc.lightingMood = obj.value(QStringLiteral("lightingMood")).toString(QStringLiteral("warm cinematic")).trimmed();
    loc.floorColorHex = obj.value(QStringLiteral("floorColorHex")).toString(QStringLiteral("#2f2a27"));
    loc.wallColorHex = obj.value(QStringLiteral("wallColorHex")).toString(QStringLiteral("#d8d1c5"));
    loc.keyProps = toStringList(obj.value(QStringLiteral("keyProps")).toArray());
    return loc;
}

QJsonObject World3dScene::toJson() const
{
    return QJsonObject{
        {QStringLiteral("sceneId"), sceneId},
        {QStringLiteral("orderIndex"), orderIndex},
        {QStringLiteral("partNumber"), partNumber},
        {QStringLiteral("clipType"), normalizeClipType(clipType)},
        {QStringLiteral("targetDurationSec"), targetDurationSec},
        {QStringLiteral("actualDurationSec"), actualDurationSec},
        {QStringLiteral("locationId"), locationId},
        {QStringLiteral("characterIds"), fromStringList(characterIds)},
        {QStringLiteral("hasPeople"), hasPeople},
        {QStringLiteral("speakerId"), speakerId},
        {QStringLiteral("listenerId"), listenerId},
        {QStringLiteral("dialogueText"), dialogueText},
        {QStringLiteral("emotionalBeat"), emotionalBeat},
        {QStringLiteral("mood"), mood},
        {QStringLiteral("cameraShot"), cameraShot},
        {QStringLiteral("actionSummary"), actionSummary},
        {QStringLiteral("visualDescription"), visualDescription},
        {QStringLiteral("videoPrompt"), videoPrompt},
        {QStringLiteral("stylePromptNotes"), stylePromptNotes},
        {QStringLiteral("isFashionUpgrade"), isFashionUpgrade},
        {QStringLiteral("heroineOutfitChangesHere"), heroineOutfitChangesHere},
        {QStringLiteral("outfitStateAfter"), outfitStateAfter},
        {QStringLiteral("productId"), productId},
        {QStringLiteral("productName"), productName},
        {QStringLiteral("productType"), productType},
        {QStringLiteral("productPriceText"), productPriceText},
        {QStringLiteral("productImagePath"), productImagePath},
        {QStringLiteral("voiceAudioPath"), voiceAudioPath},
        {QStringLiteral("voiceDurationSec"), voiceDurationSec},
        {QStringLiteral("startFrame3dPath"), startFrame3dPath},
        {QStringLiteral("endFrame3dPath"), endFrame3dPath},
        {QStringLiteral("rendered3dClipPath"), rendered3dClipPath},
        {QStringLiteral("voiced3dClipPath"), voiced3dClipPath},
        {QStringLiteral("renderRevision"), renderRevision},
        {QStringLiteral("styledStartImagePath"), styledStartImagePath},
        {QStringLiteral("styledEndImagePath"), styledEndImagePath},
        {QStringLiteral("rawVideoClipPath"), rawVideoClipPath},
        {QStringLiteral("finalClipPath"), finalClipPath},
        {QStringLiteral("usedVideoGeneratorId"), usedVideoGeneratorId},
        {QStringLiteral("state"), state},
        {QStringLiteral("imageAttemptsUsed"), imageAttemptsUsed},
        {QStringLiteral("videoAttemptsUsed"), videoAttemptsUsed},
        {QStringLiteral("currentPromptAttempts"), currentPromptAttempts},
        {QStringLiteral("escalationTier"), escalationTier},
        {QStringLiteral("qaVerdict"), qaVerdict},
        {QStringLiteral("qaNotes"), qaNotes},
        {QStringLiteral("lastError"), lastError},
        {QStringLiteral("humanFeedback"), humanFeedback},
        {QStringLiteral("queuedForFix"), queuedForFix},
        {QStringLiteral("trimToSec"), trimToSec}
    };
}

World3dScene World3dScene::fromJson(const QJsonObject &obj)
{
    World3dScene s;
    s.sceneId = obj.value(QStringLiteral("sceneId")).toString().trimmed();
    s.orderIndex = obj.value(QStringLiteral("orderIndex")).toInt(0);
    s.partNumber = qMax(1, obj.value(QStringLiteral("partNumber")).toInt(1));
    s.clipType = normalizeClipType(obj.value(QStringLiteral("clipType")).toString(QStringLiteral("dialogue")));
    double mn = 2.0, mx = 5.0;
    clipTypeDurationBounds(s.clipType, &mn, &mx);
    s.targetDurationSec = obj.value(QStringLiteral("targetDurationSec")).toDouble((mn + mx) * 0.5);
    if (s.targetDurationSec <= 0.5)
    {
        s.targetDurationSec = (mn + mx) * 0.5;
    }
    s.actualDurationSec = obj.value(QStringLiteral("actualDurationSec")).toDouble(0.0);
    s.locationId = obj.value(QStringLiteral("locationId")).toString().trimmed();
    s.characterIds = toStringList(obj.value(QStringLiteral("characterIds")).toArray());
    s.hasPeople = obj.contains(QStringLiteral("hasPeople"))
        ? obj.value(QStringLiteral("hasPeople")).toBool(!s.characterIds.isEmpty())
        : (!s.characterIds.isEmpty() || s.clipType != QLatin1String("env_product"));
    s.speakerId = obj.value(QStringLiteral("speakerId")).toString().trimmed();
    s.listenerId = obj.value(QStringLiteral("listenerId")).toString().trimmed();
    s.dialogueText = obj.value(QStringLiteral("dialogueText")).toString().trimmed();
    s.emotionalBeat = obj.value(QStringLiteral("emotionalBeat")).toString().trimmed();
    s.mood = obj.value(QStringLiteral("mood")).toString(QStringLiteral("tension")).trimmed();
    s.cameraShot = obj.value(QStringLiteral("cameraShot")).toString().trimmed();
    s.actionSummary = obj.value(QStringLiteral("actionSummary")).toString().trimmed();
    s.visualDescription = obj.value(QStringLiteral("visualDescription")).toString().trimmed();
    s.videoPrompt = obj.value(QStringLiteral("videoPrompt")).toString().trimmed();
    s.stylePromptNotes = obj.value(QStringLiteral("stylePromptNotes")).toString().trimmed();
    s.isFashionUpgrade = obj.value(QStringLiteral("isFashionUpgrade")).toBool(false);
    s.heroineOutfitChangesHere = obj.value(QStringLiteral("heroineOutfitChangesHere")).toBool(false);
    s.outfitStateAfter = obj.value(QStringLiteral("outfitStateAfter")).toString().trimmed();
    s.productId = obj.value(QStringLiteral("productId")).toString().trimmed();
    s.productName = obj.value(QStringLiteral("productName")).toString().trimmed();
    s.productType = obj.value(QStringLiteral("productType")).toString().trimmed();
    s.productPriceText = obj.value(QStringLiteral("productPriceText")).toString().trimmed();
    s.productImagePath = obj.value(QStringLiteral("productImagePath")).toString().trimmed();
    s.voiceAudioPath = obj.value(QStringLiteral("voiceAudioPath")).toString();
    s.voiceDurationSec = obj.value(QStringLiteral("voiceDurationSec")).toDouble(0.0);
    s.startFrame3dPath = obj.value(QStringLiteral("startFrame3dPath")).toString();
    s.endFrame3dPath = obj.value(QStringLiteral("endFrame3dPath")).toString();
    s.rendered3dClipPath = obj.value(QStringLiteral("rendered3dClipPath")).toString();
    s.voiced3dClipPath = obj.value(QStringLiteral("voiced3dClipPath")).toString();
    s.renderRevision = obj.value(QStringLiteral("renderRevision")).toString();
    s.styledStartImagePath = obj.value(QStringLiteral("styledStartImagePath")).toString();
    s.styledEndImagePath = obj.value(QStringLiteral("styledEndImagePath")).toString();
    s.rawVideoClipPath = obj.value(QStringLiteral("rawVideoClipPath")).toString();
    s.finalClipPath = obj.value(QStringLiteral("finalClipPath")).toString();
    s.usedVideoGeneratorId = obj.value(QStringLiteral("usedVideoGeneratorId")).toString();
    s.state = obj.value(QStringLiteral("state")).toString(QStringLiteral("PENDING"));
    s.imageAttemptsUsed = obj.value(QStringLiteral("imageAttemptsUsed")).toInt(0);
    s.videoAttemptsUsed = obj.value(QStringLiteral("videoAttemptsUsed")).toInt(0);
    s.currentPromptAttempts = obj.value(QStringLiteral("currentPromptAttempts")).toInt(0);
    s.escalationTier = obj.value(QStringLiteral("escalationTier")).toInt(0);
    s.qaVerdict = obj.value(QStringLiteral("qaVerdict")).toString();
    s.qaNotes = obj.value(QStringLiteral("qaNotes")).toString();
    s.lastError = obj.value(QStringLiteral("lastError")).toString();
    s.humanFeedback = obj.value(QStringLiteral("humanFeedback")).toString();
    s.queuedForFix = obj.value(QStringLiteral("queuedForFix")).toBool(false);
    s.trimToSec = obj.value(QStringLiteral("trimToSec")).toDouble(0.0);
    return s;
}

QJsonObject World3dReviewRound::toJson() const
{
    return QJsonObject{
        {QStringLiteral("stage"), stage},
        {QStringLiteral("roundNumber"), roundNumber},
        {QStringLiteral("done"), done},
        {QStringLiteral("summary"), summary},
        {QStringLiteral("critique"), critique}
    };
}

World3dReviewRound World3dReviewRound::fromJson(const QJsonObject &obj)
{
    World3dReviewRound r;
    r.stage = obj.value(QStringLiteral("stage")).toString();
    r.roundNumber = obj.value(QStringLiteral("roundNumber")).toInt(1);
    r.done = obj.value(QStringLiteral("done")).toBool(false);
    r.summary = obj.value(QStringLiteral("summary")).toString();
    r.critique = obj.value(QStringLiteral("critique")).toString();
    return r;
}

double World3dBeginVariant::totalDurationSec() const
{
    double sum = 0.0;
    for (const auto &sc : scenes)
    {
        sum += (sc.actualDurationSec > 0.2 ? sc.actualDurationSec : sc.targetDurationSec);
    }
    return sum;
}

QJsonObject World3dBeginVariant::toJson() const
{
    const QString review = decision == OpeningDecision::Approved ? QStringLiteral("approved")
        : decision == OpeningDecision::Rejected ? QStringLiteral("rejected") : QStringLiteral("pending");
    QJsonArray arr;
    for (const auto &sc : scenes)
    {
        arr.append(sc.toJson());
    }
    return QJsonObject{
        {QStringLiteral("variantIndex"), variantIndex},
        {QStringLiteral("label"), label},
        {QStringLiteral("hookAngle"), hookAngle},
        {QStringLiteral("beginKind"), beginKind},
        {QStringLiteral("sourceSceneIds"), fromStringList(sourceSceneIds)},
        {QStringLiteral("intenseVersionIndex"), qMax(1, intenseVersionIndex)},
        {QStringLiteral("scenes"), arr},
        {QStringLiteral("preview3dPath"), preview3dPath},
        {QStringLiteral("assembledPath"), assembledPath},
        {QStringLiteral("decision"), review}
    };
}

World3dBeginVariant World3dBeginVariant::fromJson(const QJsonObject &obj)
{
    World3dBeginVariant bv;
    bv.variantIndex = qMax(1, obj.value(QStringLiteral("variantIndex")).toInt(1));
    bv.label = obj.value(QStringLiteral("label")).toString();
    bv.hookAngle = obj.value(QStringLiteral("hookAngle")).toString();
    bv.beginKind = obj.value(QStringLiteral("beginKind")).toString(QStringLiteral("replace_prefix")).trimmed();
    if (bv.beginKind.isEmpty()) bv.beginKind = QStringLiteral("replace_prefix");
    bv.sourceSceneIds = toStringList(obj.value(QStringLiteral("sourceSceneIds")).toArray());
    bv.intenseVersionIndex = qMax(1, obj.value(QStringLiteral("intenseVersionIndex")).toInt(1));
    for (const QJsonValue &v : obj.value(QStringLiteral("scenes")).toArray())
    {
        bv.scenes << World3dScene::fromJson(v.toObject());
    }
    bv.preview3dPath = obj.value(QStringLiteral("preview3dPath")).toString();
    bv.assembledPath = obj.value(QStringLiteral("assembledPath")).toString();
    const auto decision = obj.value(QStringLiteral("decision")).toString();
    if (decision == QLatin1String("approved"))
        bv.decision = OpeningDecision::Approved;
    else if (decision == QLatin1String("rejected"))
        bv.decision = OpeningDecision::Rejected;
    return bv;
}

int World3dProductionState::activeBeginIndex() const
{
    if (selectedBeginIndex >= 0 && selectedBeginIndex < beginVariants.size()
        && beginVariants[selectedBeginIndex].decision != OpeningDecision::Rejected)
    {
        return selectedBeginIndex;
    }
    for (int i = 0; i < beginVariants.size(); ++i)
    {
        if (beginVariants[i].decision != OpeningDecision::Rejected) return i;
    }
    return -1;
}

double ClipProportions::dialoguePct() const
{
    return totalDurationSec > 0.0 ? (100.0 * dialogueSec / totalDurationSec) : 0.0;
}

double ClipProportions::silentEmotionPct() const
{
    return totalDurationSec > 0.0 ? (100.0 * silentEmotionSec / totalDurationSec) : 0.0;
}

double ClipProportions::environmentDetailPct() const
{
    return totalDurationSec > 0.0 ? (100.0 * environmentDetailSec / totalDurationSec) : 0.0;
}

double ClipProportions::otherActionPct() const
{
    return totalDurationSec > 0.0 ? (100.0 * otherActionSec / totalDurationSec) : 0.0;
}

QJsonObject World3dProductionState::toJson() const
{
    QJsonArray charsArr;
    for (const auto &ch : characters) charsArr.append(ch.toJson());
    QJsonArray locsArr;
    for (const auto &loc : locations) locsArr.append(loc.toJson());
    QJsonArray scenesArr;
    for (const auto &sc : scenes) scenesArr.append(sc.toJson());
    QJsonArray scriptRevArr;
    for (const auto &r : scriptReviewHistory) scriptRevArr.append(r.toJson());
    QJsonArray sceneRevArr;
    for (const auto &r : sceneReviewHistory) sceneRevArr.append(r.toJson());
    QJsonArray beginVarArr;
    for (const auto &bv : beginVariants) beginVarArr.append(bv.toJson());

    auto mapToJson = [](const QMap<int, QString> &m) {
        QJsonObject o;
        for (auto it = m.cbegin(); it != m.cend(); ++it)
        {
            if (!it.value().isEmpty())
            {
                o.insert(QString::number(it.key()), it.value());
            }
        }
        return o;
    };

    return QJsonObject{
        {QStringLiteral("schemaVersion"), schemaVersion},
        {QStringLiteral("productionId"), productionId},
        {QStringLiteral("title"), title},
        {QStringLiteral("hookText"), hookText},
        {QStringLiteral("postDescription"), postDescription},
        {QStringLiteral("createdAt"), createdAt},
        {QStringLiteral("updatedAt"), updatedAt},
        {QStringLiteral("config"), config.toJson()},
        {QStringLiteral("stage"), stage},
        {QStringLiteral("initialScript"), initialScript},
        {QStringLiteral("refinedScript"), refinedScript},
        {QStringLiteral("scriptReviewHistory"), scriptRevArr},
        {QStringLiteral("characters"), charsArr},
        {QStringLiteral("locations"), locsArr},
        {QStringLiteral("scenes"), scenesArr},
        {QStringLiteral("completedScriptBlockCount"), completedScriptBlockCount},
        {QStringLiteral("sceneReviewHistory"), sceneRevArr},
        {QStringLiteral("world3dSceneSpec"), world3dSceneSpec},
        {QStringLiteral("openingHooksOptimized"), openingHooksOptimized},
        {QStringLiteral("openingPrefixSceneCount"), openingPrefixSceneCount},
        {QStringLiteral("beginVariants"), beginVarArr},
        {QStringLiteral("selectedBeginIndex"), selectedBeginIndex},
        {QStringLiteral("totalTweaksUsed"), totalTweaksUsed},
        {QStringLiteral("flowProjectUrl"), flowProjectUrl},
        {QStringLiteral("musicBedPath"), musicBedPath},
        {QStringLiteral("preview3dVideoPath"), preview3dVideoPath},
        {QStringLiteral("assembledVideoPath"), assembledVideoPath},
        {QStringLiteral("finalizedShortCode"), finalizedShortCode},
        {QStringLiteral("partPreview3dPaths"), mapToJson(partPreview3dPaths)},
        {QStringLiteral("approved3dRevisions"), mapToJson(approved3dRevisions)},
        {QStringLiteral("previewRevisions"), mapToJson(previewRevisions)},
        {QStringLiteral("partAssembledVideoPaths"), mapToJson(partAssembledVideoPaths)},
        {QStringLiteral("partFinalizedShortCodes"), mapToJson(partFinalizedShortCodes)}
    };
}

World3dProductionState World3dProductionState::fromJson(const QJsonObject &obj)
{
    World3dProductionState st;
    st.schemaVersion = obj.value(QStringLiteral("schemaVersion")).toInt(1);
    st.productionId = obj.value(QStringLiteral("productionId")).toString();
    if (st.productionId.isEmpty())
    {
        st.productionId = QUuid::createUuid().toString(QUuid::WithoutBraces).left(12);
    }
    st.title = obj.value(QStringLiteral("title")).toString();
    st.hookText = obj.value(QStringLiteral("hookText")).toString();
    st.postDescription = obj.value(QStringLiteral("postDescription")).toString();
    st.createdAt = obj.value(QStringLiteral("createdAt")).toString();
    st.updatedAt = obj.value(QStringLiteral("updatedAt")).toString();
    st.config = World3dConfig::fromJson(obj.value(QStringLiteral("config")).toObject());
    st.stage = obj.value(QStringLiteral("stage")).toString(QStringLiteral("IDLE"));
    st.initialScript = obj.value(QStringLiteral("initialScript")).toString();
    st.refinedScript = obj.value(QStringLiteral("refinedScript")).toString();
    for (const QJsonValue &v : obj.value(QStringLiteral("scriptReviewHistory")).toArray())
    {
        st.scriptReviewHistory << World3dReviewRound::fromJson(v.toObject());
    }
    for (const QJsonValue &v : obj.value(QStringLiteral("characters")).toArray())
    {
        st.characters << World3dCharacter::fromJson(v.toObject());
    }
    for (const QJsonValue &v : obj.value(QStringLiteral("locations")).toArray())
    {
        st.locations << World3dLocation::fromJson(v.toObject());
    }
    for (const QJsonValue &v : obj.value(QStringLiteral("scenes")).toArray())
    {
        st.scenes << World3dScene::fromJson(v.toObject());
    }
    st.completedScriptBlockCount = qMax(0, obj.value(QStringLiteral("completedScriptBlockCount")).toInt(0));
    for (const QJsonValue &v : obj.value(QStringLiteral("sceneReviewHistory")).toArray())
    {
        st.sceneReviewHistory << World3dReviewRound::fromJson(v.toObject());
    }
    st.world3dSceneSpec = obj.value(QStringLiteral("world3dSceneSpec")).toObject();
    st.openingHooksOptimized = obj.value(QStringLiteral("openingHooksOptimized")).toBool(false);
    st.openingPrefixSceneCount = qMax(0, obj.value(QStringLiteral("openingPrefixSceneCount")).toInt(0));
    for (const QJsonValue &v : obj.value(QStringLiteral("beginVariants")).toArray())
    {
        st.beginVariants << World3dBeginVariant::fromJson(v.toObject());
    }
    st.selectedBeginIndex = qMax(0, obj.value(QStringLiteral("selectedBeginIndex")).toInt(0));
    st.totalTweaksUsed = obj.value(QStringLiteral("totalTweaksUsed")).toInt(0);
    st.flowProjectUrl = obj.value(QStringLiteral("flowProjectUrl")).toString().trimmed();
    st.musicBedPath = obj.value(QStringLiteral("musicBedPath")).toString();
    st.preview3dVideoPath = obj.value(QStringLiteral("preview3dVideoPath")).toString();
    st.assembledVideoPath = obj.value(QStringLiteral("assembledVideoPath")).toString();
    st.finalizedShortCode = obj.value(QStringLiteral("finalizedShortCode")).toString();

    auto jsonToMap = [](const QJsonObject &o) {
        QMap<int, QString> m;
        for (auto it = o.begin(); it != o.end(); ++it)
        {
            bool ok = false;
            const int k = it.key().toInt(&ok);
            if (ok && !it.value().toString().isEmpty())
            {
                m.insert(k, it.value().toString());
            }
        }
        return m;
    };
    st.partPreview3dPaths = jsonToMap(obj.value(QStringLiteral("partPreview3dPaths")).toObject());
    st.approved3dRevisions = jsonToMap(obj.value(QStringLiteral("approved3dRevisions")).toObject());
    st.previewRevisions = jsonToMap(obj.value(QStringLiteral("previewRevisions")).toObject());
    st.partAssembledVideoPaths = jsonToMap(obj.value(QStringLiteral("partAssembledVideoPaths")).toObject());
    st.partFinalizedShortCodes = jsonToMap(obj.value(QStringLiteral("partFinalizedShortCodes")).toObject());
    return st;
}

bool World3dProductionState::saveToFile(const QString &filePath) const
{
    World3dProductionState copy = *this;
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    if (copy.productionId.isEmpty())
    {
        copy.productionId = QUuid::createUuid().toString(QUuid::WithoutBraces).left(12);
    }
    if (copy.createdAt.isEmpty())
    {
        copy.createdAt = now;
    }
    copy.updatedAt = now;

    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly))
    {
        return false;
    }
    file.write(QJsonDocument(copy.toJson()).toJson(QJsonDocument::Indented));
    return file.commit();
}

bool World3dProductionState::loadFromFile(const QString &filePath, World3dProductionState *outState)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
    {
        return false;
    }
    if (outState)
    {
        *outState = fromJson(doc.object());
    }
    return true;
}

QJsonObject World3dProductionState::toCreativeDna(const QString &shortCode,
                                                  const QString &deliveryPart) const
{
    const ClipProportions props = computeClipProportions(scenes);
    QJsonArray gensUsed;
    QSet<QString> seenGens;
    for (const auto &sc : scenes)
    {
        if (!sc.usedVideoGeneratorId.isEmpty() && !seenGens.contains(sc.usedVideoGeneratorId))
        {
            seenGens.insert(sc.usedVideoGeneratorId);
            gensUsed.append(sc.usedVideoGeneratorId);
        }
    }
    return QJsonObject{
        {QStringLiteral("schemaVersion"), 1},
        {QStringLiteral("generationMethod"), QStringLiteral("world_3d")},
        {QStringLiteral("shortCode"), shortCode},
        {QStringLiteral("deliveryPart"), deliveryPart},
        {QStringLiteral("productionId"), productionId},
        {QStringLiteral("createdAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {QStringLiteral("title"), title},
        {QStringLiteral("idea"), config.idea},
        {QStringLiteral("socialNeedId"), config.socialNeedId},
        {QStringLiteral("narrativeMechanismId"), config.narrativeMechanismId},
        {QStringLiteral("sourceStoryTemplateId"), config.sourceStoryTemplateId},
        {QStringLiteral("sourceStoryTemplateName"), config.sourceStoryTemplateName},
        {QStringLiteral("styleId"), config.styleId},
        {QStringLiteral("threeDOnly"), config.threeDOnly},
        {QStringLiteral("fashionUpgradeEnabled"), config.fashionUpgradeEnabled},
        {QStringLiteral("pradizeDomain"), config.pradizeDomain},
        {QStringLiteral("targetDurationSec"), config.targetDurationSec},
        {QStringLiteral("totalParts"), config.totalParts},
        {QStringLiteral("numberOfBegins"), config.numberOfBegins},
        {QStringLiteral("minSecBegin"), config.minSecBegin},
        {QStringLiteral("selectedBeginIndex"), selectedBeginIndex},
        {QStringLiteral("actualDurationSec"), props.totalDurationSec},
        {QStringLiteral("sceneCount"), int(scenes.size())},
        {QStringLiteral("characterCount"), int(characters.size())},
        {QStringLiteral("videoGeneratorsUsed"), gensUsed},
        {QStringLiteral("totalTweaksUsed"), totalTweaksUsed},
        {QStringLiteral("hook"), hookText}
    };
}

QList<int> World3dProductionState::sceneIndicesForPart(int partNumber) const
{
    QList<int> out;
    for (int i = 0; i < scenes.size(); ++i)
    {
        if (partNumber <= 0 || scenes[i].partNumber == partNumber)
        {
            out << i;
        }
    }
    return out;
}

bool World3dProductionState::isPartRendered(int partNumber) const
{
    const QList<int> indices = sceneIndicesForPart(partNumber);
    if (indices.isEmpty())
    {
        return false;
    }
    const auto rendered = [](const World3dScene &scene) {
        const QString path = scene.finalClipPath.isEmpty() ? scene.voiced3dClipPath : scene.finalClipPath;
        return QFile::exists(path);
    };
    int start = 0;
    if (partNumber <= 1 && !beginVariants.isEmpty() && openingPrefixSceneCount > 0)
    {
        const int active = activeBeginIndex();
        if (active < 0) return false;
        if (active > 0)
        {
            const auto &opening = beginVariants[active].scenes;
            if (opening.isEmpty() || !std::all_of(opening.cbegin(), opening.cend(), rendered)) return false;
            start = beginVariants[active].isFlashForwardPreview() ? 0 : openingPrefixSceneCount;
        }
    }
    for (int idx : indices)
        if (idx >= start && !rendered(scenes[idx])) return false;
    return true;
}

const World3dCharacter *World3dProductionState::findCharacter(const QString &id) const
{
    for (const auto &ch : characters)
    {
        if (ch.id.compare(id, Qt::CaseInsensitive) == 0
            || ch.name.compare(id, Qt::CaseInsensitive) == 0)
        {
            return &ch;
        }
    }
    return nullptr;
}

const World3dLocation *World3dProductionState::findLocation(const QString &id) const
{
    for (const auto &loc : locations)
    {
        if (loc.id.compare(id, Qt::CaseInsensitive) == 0
            || loc.name.compare(id, Qt::CaseInsensitive) == 0)
        {
            return &loc;
        }
    }
    return nullptr;
}

QStringList validateConfig(const World3dConfig &config)
{
    QStringList issues;
    if (config.idea.trimmed().isEmpty())
    {
        issues << QObject::tr("Idea is mandatory and cannot be empty.");
    }
    const int minDurSec = config.minTargetDurationSec();
    if (config.targetDurationSec < minDurSec)
    {
        issues << (config.hasStoryTemplate()
                       ? QObject::tr("Target duration must be at least %1 seconds when using a Story DNA template.").arg(minDurSec)
                       : QObject::tr("Target duration must be at least 5 minutes (300 seconds)."));
    }
    if (config.totalParts < 1)
    {
        issues << QObject::tr("Total parts must be at least 1.");
    }
    if (config.numberOfBegins < 1)
    {
        issues << QObject::tr("Number of begins must be at least 1.");
    }
    if (config.numberOfBegins > 1 && config.minSecBegin < 3)
    {
        issues << QObject::tr("Min sec begin must be at least 3 seconds when Number of begins > 1.");
    }
    const int sumPct = config.dialoguePct + config.silentEmotionPct
                       + config.environmentDetailPct + config.otherActionPct;
    if (sumPct != 100)
    {
        issues << QObject::tr("Clip type proportions must sum to 100% (currently %1%).").arg(sumPct);
    }
    if (!config.effectiveThreeDOnly() && config.videoGeneratorIds.isEmpty())
    {
        issues << QObject::tr("Select at least one video clip generator, or enable '3D generation only'.");
    }
    return issues;
}

QString validateSimpleAction(const QString &actionText)
{
    const QString text = actionText.trimmed();
    if (text.isEmpty())
    {
        return {};
    }
    // Check Method 3's proven visual-risk staging rules first
    const QString dramaRisk = Storytelling::Direction::visualRisk(text, false);
    if (!dramaRisk.isEmpty())
    {
        return dramaRisk;
    }

    // Explicit ban on complex combat / acrobatic / fast-choreography actions that fail video generation
    static const QRegularExpression kForbiddenActions(
        QStringLiteral(
            "\\b(lightsaber|light\\s+saber|sword\\s*fight|duel\\s+with\\s+swords|mma\\b|"
            "mixed\\s+martial\\s+arts|martial\\s+arts|kung\\s*fu|karate\\s+fight|boxing\\s+match|"
            "fist\\s*fight|bar\\s+brawl|brawl|wrestl(?:e|ing)|backflip|somersault|parkour|"
            "car\\s+chase|high[- ]speed\\s+chase|gun\\s*fight|shootout|explosion|exploding|"
            "crowd\\s+stampede|riot|flying\\s+kick|roundhouse\\s+kick|grappling|tackle(?:s|d|ing)?)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = kForbiddenActions.match(text);
    if (m.hasMatch())
    {
        return QObject::tr(
            "Complex action '%1' is forbidden: each scene must use simple grounded actions "
            "(no fighting, combat choreography, acrobatics, or chaotic stunts).")
            .arg(m.captured(0));
    }
    return {};
}

ClipProportions computeClipProportions(const QList<World3dScene> &scenes)
{
    ClipProportions p;
    for (const auto &sc : scenes)
    {
        const double d = (sc.actualDurationSec > 0.2) ? sc.actualDurationSec : sc.targetDurationSec;
        p.totalDurationSec += d;
        const QString t = normalizeClipType(sc.clipType);
        if (t == QLatin1String("dialogue")) p.dialogueSec += d;
        else if (t == QLatin1String("silent_emotion")) p.silentEmotionSec += d;
        else if (t == QLatin1String("env_product")) p.environmentDetailSec += d;
        else p.otherActionSec += d;
    }
    return p;
}

QStringList validateScenePlan(const World3dProductionState &state, double proportionTolerancePct)
{
    QStringList issues;
    if (state.scenes.isEmpty())
    {
        issues << QObject::tr("Scene plan has no scenes.");
        return issues;
    }
    const ClipProportions props = computeClipProportions(state.scenes);
    if (props.totalDurationSec + 0.5 < state.config.targetDurationSec)
    {
        issues << QObject::tr("Total planned duration (%1s) is below the minimum target (%2s).")
                      .arg(props.totalDurationSec, 0, 'f', 1)
                      .arg(state.config.targetDurationSec);
    }

    auto checkPct = [&](const QString &name, double actual, int target) {
        if (std::fabs(actual - double(target)) > proportionTolerancePct)
        {
            issues << QObject::tr("%1 share is %2% (target %3% ±%4%).")
                          .arg(name)
                          .arg(actual, 0, 'f', 1)
                          .arg(target)
                          .arg(proportionTolerancePct, 0, 'f', 0);
        }
    };
    checkPct(QObject::tr("Spoken dialogue"), props.dialoguePct(), state.config.dialoguePct);
    checkPct(QObject::tr("Silent emotional reaction"), props.silentEmotionPct(), state.config.silentEmotionPct);
    checkPct(QObject::tr("Environment / product detail"), props.environmentDetailPct(), state.config.environmentDetailPct);
    checkPct(QObject::tr("Other silent action"), props.otherActionPct(), state.config.otherActionPct);

    for (int i = 0; i < state.scenes.size(); ++i)
    {
        const auto &sc = state.scenes[i];
        const QString tag = sc.sceneId.isEmpty() ? QStringLiteral("scene_%1").arg(i + 1) : sc.sceneId;
        const QString actionRisk = validateSimpleAction(sc.actionSummary + QLatin1Char(' ') + sc.visualDescription);
        if (!actionRisk.isEmpty())
        {
            issues << QObject::tr("%1: %2").arg(tag, actionRisk);
        }
        double mn = 1.0, mx = 6.0;
        clipTypeDurationBounds(sc.clipType, &mn, &mx);
        const bool isSilentClip = normalizeClipType(sc.clipType) != QLatin1String("dialogue");
        const double minAllowed = isSilentClip ? mn : (mn - 0.5);
        const double maxAllowed = isSilentClip ? mx : (mx + 1.5);
        if (sc.targetDurationSec < minAllowed || sc.targetDurationSec > maxAllowed)
        {
            issues << QObject::tr("%1 (%2): duration %3s outside recommended %4-%5s range.")
                          .arg(tag, sc.clipType)
                          .arg(sc.targetDurationSec, 0, 'f', 1)
                          .arg(mn, 0, 'f', 0)
                          .arg(mx, 0, 'f', 0);
        }
        if (normalizeClipType(sc.clipType) == QLatin1String("dialogue") && sc.dialogueText.trimmed().isEmpty())
        {
            issues << QObject::tr("%1: spoken dialogue scene is missing dialogueText.").arg(tag);
        }
    }
    return issues;
}

QStringList validateOpeningFirst5Sec(const QList<World3dScene> &scenes)
{
    QStringList issues;
    if (scenes.isEmpty())
    {
        issues << QObject::tr("Opening has no scenes.");
        return issues;
    }

    const World3dScene &first = scenes.first();
    const double firstDur = first.actualDurationSec > 0.2 ? first.actualDurationSec : first.targetDurationSec;
    if (!first.hasPeople)
    {
        issues << QObject::tr(
            "Shot 1 (%1) has no people (empty establishing/prop shot) — the first 2 seconds must open "
            "immediately on human conflict, shock, or an intense facial expression.")
                      .arg(first.sceneId);
    }
    if (firstDur > 3.55)
    {
        issues << QObject::tr(
            "Shot 1 (%1) is %2s long (> 3.5s) — split the opening into punchier 1.8-3.2s beats so there is "
            "a dynamic visual/emotional cut inside the first 5 seconds.")
                      .arg(first.sceneId).arg(firstDur, 0, 'f', 1);
    }
    if (scenes.size() < 2)
    {
        issues << QObject::tr("Opening needs at least 2 rapid beats inside the first 5 seconds.");
    }

    double accum = 0.0;
    for (int i = 0; i < scenes.size() && accum < 5.0; ++i)
    {
        const auto &sc = scenes[i];
        const QString risk = validateSimpleAction(sc.actionSummary + QLatin1Char(' ') + sc.visualDescription);
        if (!risk.isEmpty())
        {
            issues << QObject::tr("Opening shot %1 fails simple-action guard: %2").arg(sc.sceneId, risk);
        }
        accum += qMax(0.5, sc.actualDurationSec > 0.2 ? sc.actualDurationSec : sc.targetDurationSec);
    }
    return issues;
}

int computeOpeningPrefixCount(const QList<World3dScene> &scenes, int minSecBegin)
{
    if (scenes.isEmpty())
    {
        return 0;
    }
    double accum = 0.0;
    int count = 0;
    for (int i = 0; i < scenes.size(); ++i)
    {
        if (scenes[i].partNumber != 1)
        {
            break;
        }
        const double d = (scenes[i].actualDurationSec > 0.2)
            ? scenes[i].actualDurationSec
            : qMax(0.5, scenes[i].targetDurationSec);
        accum += d;
        ++count;
        // Strictly greater than minSecBegin, NEVER cutting inside a small scene!
        if (accum > double(minSecBegin))
        {
            break;
        }
    }
    return count;
}

QStringList splitSubtitleChunks(const QString &dialogueText)
{
    const QString cleaned = dialogueText.simplified();
    if (cleaned.isEmpty())
    {
        return {};
    }

    auto isNonTerminalAbbrev = [](const QString &token) {
        QString core = token;
        while (!core.isEmpty() && (core.startsWith(QLatin1Char('"')) || core.startsWith(QLatin1Char('\''))
                                   || core.startsWith(QChar(0x201C)) || core.startsWith(QChar(0x2018))
                                   || core.startsWith(QLatin1Char('('))))
        {
            core.remove(0, 1);
        }
        static const QSet<QString> kAbbrevs{
            QStringLiteral("mr."), QStringLiteral("mrs."), QStringLiteral("ms."),
            QStringLiteral("dr."), QStringLiteral("prof."), QStringLiteral("sr."),
            QStringLiteral("jr."), QStringLiteral("st."), QStringLiteral("lt."),
            QStringLiteral("capt."), QStringLiteral("sgt."), QStringLiteral("rev."),
            QStringLiteral("hon."), QStringLiteral("gov."), QStringLiteral("sen."),
            QStringLiteral("rep."), QStringLiteral("no."), QStringLiteral("vs."),
            QStringLiteral("etc."), QStringLiteral("u.s."), QStringLiteral("a.m."),
            QStringLiteral("p.m.")
        };
        return kAbbrevs.contains(core.toLower());
    };

    const QStringList words = cleaned.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QStringList chunks;
    QStringList currentWords;
    int currentChars = 0;

    for (const QString &w : words)
    {
        const int nextChars = currentWords.isEmpty() ? int(w.size()) : (currentChars + 1 + int(w.size()));
        const QString lastWord = currentWords.isEmpty() ? QString{} : currentWords.last();
        const bool lastIsAbbrev = !lastWord.isEmpty() && isNonTerminalAbbrev(lastWord);
        const bool punctBreak = !lastWord.isEmpty() && !lastIsAbbrev
            && (lastWord.endsWith(QLatin1Char('.')) || lastWord.endsWith(QLatin1Char('?'))
                || lastWord.endsWith(QLatin1Char('!')) || lastWord.endsWith(QLatin1Char(','))
                || lastWord.endsWith(QLatin1Char(';')) || lastWord.endsWith(QChar(0x2014)));

        const bool shouldBreak = !currentWords.isEmpty()
            && (currentWords.size() >= 5 || nextChars > 30 || (punctBreak && currentWords.size() >= 2));

        if (shouldBreak)
        {
            if (lastIsAbbrev)
            {
                if (nextChars <= 36)
                {
                    currentWords << w;
                    currentChars = nextChars;
                    continue;
                }
                if (currentWords.size() >= 2)
                {
                    // Carry the honorific into the next chunk so it stays attached to the surname.
                    const QString honorific = currentWords.takeLast();
                    chunks << currentWords.join(QLatin1Char(' '));
                    currentWords = {honorific, w};
                    currentChars = int(honorific.size()) + 1 + int(w.size());
                    continue;
                }
            }
            chunks << currentWords.join(QLatin1Char(' '));
            currentWords = {w};
            currentChars = int(w.size());
        }
        else
        {
            currentWords << w;
            currentChars = nextChars;
        }
    }

    if (!currentWords.isEmpty())
    {
        const QString tail = currentWords.join(QLatin1Char(' '));
        if (!chunks.isEmpty() && currentWords.size() == 1
            && (chunks.last().size() + 1 + tail.size()) <= 34)
        {
            chunks.last() += QLatin1Char(' ') + tail;
        }
        else
        {
            chunks << tail;
        }
    }
    return chunks;
}

void ensurePartAssignments(QList<World3dScene> &scenes, int totalParts)
{
    if (scenes.isEmpty())
    {
        return;
    }
    const int parts = qMax(1, totalParts);
    if (parts == 1)
    {
        for (auto &sc : scenes)
        {
            sc.partNumber = 1;
        }
        return;
    }

    // Check whether existing partNumber values already cover all parts monotonically
    QSet<int> covered;
    bool monotonic = true;
    int prevPart = 1;
    for (const auto &sc : scenes)
    {
        if (sc.partNumber < 1 || sc.partNumber > parts || sc.partNumber < prevPart)
        {
            monotonic = false;
            break;
        }
        prevPart = sc.partNumber;
        covered.insert(sc.partNumber);
    }
    if (monotonic && covered.size() == parts)
    {
        return;
    }

    // Deterministically distribute scenes into `parts` balanced contiguous blocks by duration
    double totalDur = 0.0;
    for (const auto &sc : scenes)
    {
        totalDur += (sc.actualDurationSec > 0.2 ? sc.actualDurationSec : qMax(0.5, sc.targetDurationSec));
    }
    const double targetPerPart = totalDur / double(parts);
    double accum = 0.0;
    int curPart = 1;
    for (int i = 0; i < scenes.size(); ++i)
    {
        const int remainingScenes = int(scenes.size()) - i;
        const int remainingPartsAfterThis = parts - curPart;
        scenes[i].partNumber = curPart;
        accum += (scenes[i].actualDurationSec > 0.2 ? scenes[i].actualDurationSec : qMax(0.5, scenes[i].targetDurationSec));
        if (curPart < parts
            && (accum >= targetPerPart * double(curPart) || remainingScenes - 1 <= remainingPartsAfterThis))
        {
            ++curPart;
        }
    }
}

} // namespace World3d
