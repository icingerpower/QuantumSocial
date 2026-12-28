#ifndef ABSTRACTVIDEOGENERATOR_H
#define ABSTRACTVIDEOGENERATOR_H

#include <functional>
#include <memory>

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

#include <QCoro/QCoroTask>

class QProcess;

// Base class for text/image -> video generation backends.
//
// The first backend drives Gemini through a browser; future ones may call
// HTTP APIs instead (e.g. the ByteDance/Seedance API) — an implementation is
// free to do either, callers only ever see this interface and the registry,
// so adding a backend never changes generic code (same self-registering
// pattern as AbstractSocialAccount and AbstractCli: DECLARE_VIDEO_GENERATOR
// in the subclass's .cpp, discovery via ALL_VIDEO_GENERATORS()).
class AbstractVideoGenerator
{
public:
    struct Result
    {
        QString videoPath;      // generated file; empty on failure
        QString errorMessage;
        // true when the backend refused the prompt (content policy) — the
        // caller can retry with a slightly modified prompt, unlike ordinary
        // failures (timeouts, crashed browser...).
        bool rejected = false;
        // False for local setup errors (for example a missing browser
        // dependency): changing the prompt and launching another worker can
        // never fix those, so the workflow must stop after the first result.
        bool retryable = true;
        // The browser/worker connection was lost. A repeat can retry the
        // same inputs after relaunch without treating this as a refusal.
        bool browserLost = false;
        // The active conversation URL (for multi-turn / multi-video workflows)
        QString conversationUrl;
        bool promptSubmitted = false;
        // True when generation was blocked because of an account quota or rate limit.
        bool quotaExceeded = false;
        // Optional ISO-8601 UTC timestamp when quota resets (e.g. "2026-12-24T13:30:00Z"),
        // extracted from Gemini/Flow banners or `grok usage`. Empty if unknown.
        QString quotaResetAtIso;
        // Optional seconds until quota resets (-1 = unknown).
        int retryAfterSec = -1;
        // Credits reported by the backend for this generation (-1 = unknown).
        int creditsUsed = -1;
        // Distinguish failures before Generate from an uncertain paid submission.
        QString failureKind;
    };

    // Per-call observer passed only in memory. An empty message polls for Stop.
    using WorkerObserver = std::function<bool(const QString &)>;

    // Describes how input images should be interpreted by a video backend.
    enum class ImageInputMode
    {
        Auto,               // Backend decides from its own settings / image count
        ComposedStartFrame, // Image is an already-composed scene for Frame 0
        SubjectReference,   // Image(s) are subject/product ingredients (avoid locking Frame 0 to a cutout)
        StartAndEndFrames   // Image 0 = Frame 0 (Start), Image 1 = final frame (End)
    };

    static QString imageInputModeToString(ImageInputMode mode);
    static ImageInputMode imageInputModeFromString(const QString &value);

    // Additional timed segment appended after the initial clip on backends
    // that support native timeline extensions (e.g. Flow's Extend/Prolonger).
    struct TimelineSegment
    {
        QString prompt;
        QStringList imagePaths; // Optional new product/angle image(s) for this segment
        int durationSec = 0;    // 0 = backend default
    };

    struct Capabilities
    {
        bool supportsSubjectReferenceImages = true;
        bool supportsStartEndFrames = false;
        // True when the backend strictly pixel-locks Frame 0 to the input
        // image in ComposedStartFrame / StartAndEndFrames mode (e.g. Google
        // Flow Frames/Début), false when the backend treats the image as
        // visual guidance that can drift if the prompt contradicts it (e.g. Gemini).
        bool supportsStrictFirstFrameLock = false;
        bool supportsNativeContinuation = false;
        bool supportsTimelineExtensions = false;
        int minDurationSec = 0;
        int maxDurationSec = 0;
    };

    // One tunable setting of a backend. Each backend declares its own list;
    // TableGenerationSettings turns them into an editable table persisted in
    // the working directory and hands the current values back to generate().
    struct SettingSpec
    {
        QString key;            // e.g. "maxTriesPerPrompt"
        QString label;          // human-readable description
        QVariant defaultValue;  // also defines the value's type
    };

    // Both defined out-of-line (in the .cpp, where QProcess is complete) so
    // this header can keep QProcess merely forward-declared despite the
    // unique_ptr member below — an inline/implicit one would need the full
    // type in every subclass's translation unit.
    AbstractVideoGenerator();
    virtual ~AbstractVideoGenerator();

    // Unique id identifying the backend (e.g. "gemini-browser").
    virtual QString getId() const = 0;

    // Human-readable name (e.g. "Gemini (browser)").
    virtual QString getName() const = 0;

    // Lower value = preferred earlier when breaking ties or in sequential
    // quota-failover routing (e.g. Gemini = 10, Google Flow = 20).
    virtual int defaultPriority() const;

    // Default relative weight for multi-generator distribution (0 disables the
    // backend in automatic routing; positive values are ponderated across all
    // active backends).
    virtual int defaultUsageWeight() const;

    // Declares backend capabilities (subject references, start/end keyframes,
    // native continuation, multi-segment timeline extensions, duration range).
    virtual Capabilities capabilities() const;

    // The settings this backend understands; they differ per backend, so the
    // settings pane builds itself from this. Default: none.
    virtual QList<SettingSpec> availableSettings() const;

    // Maximum new segment to retain in a multi-video continuation. Zero
    // leaves the provider's download intact.
    virtual double continuationDurationSeconds(const QVariantMap &settings) const;

    // Generates one video from the prompt — optionally starting from input
    // image(s) — into outputDir. `settings` holds the current values for
    // this backend's availableSettings() keys. May take many minutes
    // (browser backends can also wait for an interactive login on first
    // run).
    virtual QCoro::Task<Result> generate(const QString &prompt,
                                         const QStringList &imagePaths,
                                         const QString &outputDir,
                                         const QVariantMap &settings) const = 0;

    struct DeleteConversationsResult
    {
        QStringList deletedUrls;
        QStringList failedUrls;
        QString errorMessage;
    };

    // Best-effort cleanup of a remote conversation (e.g. after a multi-video
    // workflow finishes downloading its final step or is abandoned). Default: no-op.
    virtual QCoro::Task<void> deleteConversation(const QString &conversationUrl,
                                                 const QVariantMap &settings) const;

    // Deletes one or more remote conversations (launching the backend worker on
    // demand if it is not already running). Default: unsupported.
    virtual QCoro::Task<DeleteConversationsResult> deleteConversations(
        const QStringList &conversationUrls,
        const QVariantMap &settings) const;

    // Shuts down this backend's persistent worker process (if running),
    // which cleanly closes the browser context and releases any profile locks.
    virtual void stopWorker();

    // True when the persistent worker process is currently running.
    bool isWorkerRunning() const;

    // Shuts down persistent workers across all registered video generators.
    static void stopAllWorkers();

    // Returns all registered backends keyed by id.
    static const QMap<QString, AbstractVideoGenerator *> &ALL_VIDEO_GENERATORS();

    // Used by DECLARE_VIDEO_GENERATOR to register a backend at startup.
    class Recorder
    {
    public:
        explicit Recorder(AbstractVideoGenerator *generator);
        ~Recorder();

    private:
        QString m_id;
        AbstractVideoGenerator *m_generator = nullptr;
        AbstractVideoGenerator *m_previous = nullptr;
    };

protected:
    // Shared infrastructure for script-driven backends: writes the prompt to
    // <outputDir>/generation_prompt.txt (argv has size limits, prompts do
    // not), then talks to a LONG-LIVED worker process running the given
    // Python script (must live next to this file, in model/videogen/),
    // started as `<script> --worker` on first use and kept alive afterwards.
    // One '\n'-terminated JSON request per call:
    //     {"promptFile":..., "outputDir":..., "settings":{...}, "images":[...]}
    // answered by one '\n'-terminated JSON line:
    //     {"video": <path|null>, "error": <string|null>, "rejected": <bool>}
    //
    // Long-lived on purpose: a browser-driven backend then keeps the SAME
    // browser (and login) across every retry, instead of the previous
    // one-process-per-attempt model that popped a fresh window on each try
    // and raced the previous Chrome's profile lock while it was still
    // shutting down. A worker that dies is simply relaunched on the next
    // call.
    QCoro::Task<Result> runGeneratorScript(const QString &scriptFileName,
                                           const QString &prompt,
                                           const QStringList &imagePaths,
                                           const QString &outputDir,
                                           const QVariantMap &settings) const;
    QCoro::Task<void> runDeleteConversationInWorker(const QString &conversationUrl,
                                                    const QVariantMap &settings) const;
    QCoro::Task<DeleteConversationsResult> runDeleteConversationsInWorker(
        const QString &scriptFileName,
        const QStringList &conversationUrls,
        const QVariantMap &settings) const;

private:
    void _stopWorkerInternal() const;
    // This backend's worker (see runGeneratorScript). mutable because
    // generate() — and so runGeneratorScript() — is const on what are
    // process-wide singletons.
    mutable std::unique_ptr<QProcess> m_worker;

    static QMap<QString, AbstractVideoGenerator *> &getGenerators();
};

#define DECLARE_VIDEO_GENERATOR(NEW_CLASS)                                       \
    NEW_CLASS instance##NEW_CLASS;                                               \
    AbstractVideoGenerator::Recorder recorder##NEW_CLASS{&instance##NEW_CLASS};

#endif // ABSTRACTVIDEOGENERATOR_H
