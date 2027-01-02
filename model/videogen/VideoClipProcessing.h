#ifndef VIDEOCLIPPROCESSING_H
#define VIDEOCLIPPROCESSING_H

#include <QStringList>
#include <functional>
#include <QCoro/QCoroTask>

namespace VideoClipProcessing
{
struct Result
{
    QString path;
    QString error;
};

struct ContinuationResult
{
    QString path;              // Isolated new segment (for keyframe validation & N-step concat)
    QString nativeMergedPath;  // Non-empty when source already cleanly equals [previousClip + newSegment]
    bool hadPrependedPrefix = false;
    double prefixDuration = 0.0;
    QString error;
};

struct MotionGrade
{
    double durationSec = 0.0;
    double openingFreezeSec = 0.0; // > 0 when opening frames freeze on a static starting image
    int sceneCutCount = 0;         // Number of distinct camera angle / scene cuts (scene > 0.28)
    int qualityScore = 80;         // 0..100 composite motion & hook readiness score
    QString error;
};

struct VideoMetadata
{
    double durationSec = 0.0;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    bool hasAudio = false;
    QString error;
};

struct ShotSegment
{
    double startSec = 0.0;
    double endSec = 0.0;
    double cutScore = 0.0;
};

struct ShotCutsResult
{
    VideoMetadata metadata;
    QList<ShotSegment> shots;
    QString error;
};

// Probe the video stream without decoding the entire export. Zero on failure.
QCoro::Task<double> durationSeconds(QString source);
// Full ffprobe inspection returning duration, dimensions, fps, and audio presence.
QCoro::Task<VideoMetadata> probeMetadata(QString source);
// Deterministic FFmpeg camera-cut detector returning contiguous [startSec, endSec] shots.
QCoro::Task<ShotCutsResult> detectCameraCuts(QString source,
                                             double sceneThreshold = 0.27,
                                             double minShotSec = 0.35);
// Fast accurate clip slice [startSec, endSec] written atomically to destination.
QCoro::Task<Result> sliceClip(QString source, double startSec, double endSec, QString destination);
// Fast single-frame JPEG/PNG thumbnail extraction at timestampSec.
QCoro::Task<Result> extractFrame(QString source, double timestampSec, QString destination, int maxHeight = 360);
// Extract lightweight mono 16 kHz audio track for transcription / CLI inspection.
QCoro::Task<Result> extractAudio(QString source, QString destination);

// Keep short clips unchanged; encode an accurate tail when a download is longer.
QCoro::Task<Result> trimTail(QString source, double seconds);
// Trim a clip down to its leading N seconds (e.g. 2.5s "Before / Belief A" beat in an A->B opposition cut).
QCoro::Task<Result> trimHead(QString source, double seconds);
// Render a crisp short still-to-video beat clip (e.g. 1.5s Step 1/Step 2 beat in an outfit-upgrade montage)
// with subtle editorial Ken Burns zoom so it merges seamlessly with animated Flow/Gemini hero clips.
QCoro::Task<Result> createStillBeatClip(QString imagePath, QString destination,
                                        double durationSec = 1.5,
                                        int width = 720, int height = 1280);
// Render a silky 5s editorial Ken Burns slow-zoom MP4 (with silent AAC audio stream) from a single
// editorial image so high-save single images (quote posters / 4-pair comparison grids) publish
// directly to TikTok with zero Veo/Flow video quota needed.
QCoro::Task<Result> createKenBurnsVideoFromImage(QString imagePath, QString destination,
                                                 double durationSec = 5.0,
                                                 int width = 720, int height = 1280,
                                                 int panVariant = 0);
// Render a fast multi-product showcase video (e.g. 10 Pradize products × 1.0s = 10.0s)
// from real product/editorial images using alternating punch-zoom motion beats, merged into
// a single normalized 9:16 H.264 MP4 with silent AAC audio ready for overlays / TikTok sound.
QCoro::Task<Result> createRapidShowcaseFromImages(QStringList imagePaths, QString destination,
                                                  double secondsPerImage = 1.0,
                                                  int width = 720, int height = 1280);
// Compose 4 successful videos into a synchronized 2x2 vertical grid playing all 4 clips
// simultaneously (each quadrant scaled/cropped to half canvas with clean hairline dividers,
// looping any shorter clip up to targetDurationSec, silent/single clean AAC audio).
QCoro::Task<Result> composeGrid2x2(QStringList fourClips, QString destination,
                                   double targetDurationSec = 7.0,
                                   int width = 720, int height = 1280);
// Detect whether a continuation download prepended previousClip (via duration + prefix SSIM):
// - Standalone clip (no prepended prefix): returns source untouched (zero re-encode).
// - Direct 2-clip merge (starts with previousClip): trims from exact previousClip duration
//   for validation/takes, and exposes source as nativeMergedPath for lossless 2-step output.
// - Cumulative multi-turn merge: trims the trailing fallbackSeconds segment.
QCoro::Task<ContinuationResult> prepareContinuation(
    QString source, QString previousClip, double fallbackSeconds);
// Fast deterministic ffmpeg motion/freeze/scene-cut outcome grader (<200ms on a 10-20s clip).
QCoro::Task<MotionGrade> gradeClipMotion(QString source, bool expectsMultipleAngles = false);
// Normalize video/audio streams and concatenate in the supplied step order.
QCoro::Task<Result> merge(QStringList sources, QString destination,
                         std::function<bool()> stillCurrent = {});
// Uniform audio mastering for assembled native-audio videos (stream-copies video losslessly):
// removes low rumble, normalizes dialogue loudness to EBU R128 (-16 LUFS), and optionally layers
// a subtle speech-ducked continuous music/room-tone bed to smooth acoustic jumps across cuts.
QCoro::Task<Result> masterDialogAudio(QString sourceVideo,
                                      QString destination,
                                      QString musicBedPath = {},
                                      double musicVolume = 0.055);
}

#endif
