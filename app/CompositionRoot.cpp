#include "app/CompositionRoot.h"

#include "core/doc/TypedText.h"

#include "app/BackendRasterizer.h"
#include "app/BackendTextExtractor.h"
#include "app/CrashHandler.h"

#include "pdf/BackendFactory.h"
#include "pdf/render/FontResolverBridge.h"

#include "core/render/RenderRequest.h"
#include "core/settings/SettingsSchema.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QUrl>
#include <QMetaObject>
#include <QStandardPaths>
#include <QtGlobal>

#include <algorithm>
#include <string>
#include <utility>

namespace rawpage::app {
namespace {

using core::LogSubsystem;

// Megabytes as the settings table spells them, to bytes as the cache counts them. One conversion,
// in one place: a `* 1024 * 1024` written at three call sites is three chances to write `1000`.
std::size_t megabytes(int mb)
{
    return mb <= 0 ? 0u : static_cast<std::size_t>(mb) * 1024u * 1024u;
}

// Where the disk tile cache lives. `%LOCALAPPDATA%\RawPage	ilecache\` -- LOCAL rather than
// roaming, because a cache that followed a user between machines over the network would be the
// worst of both: slow to reach and useless when it arrived. Choosing it is `app/`'s job by rule --
// `core/render/DiskTileStore` takes a directory and names none.
QString diskCacheDirectory()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
        .filePath(QStringLiteral("tilecache"));
}

} // namespace

CompositionRoot::CompositionRoot(Options options)
    : options_(std::move(options))
{
    // BEFORE Settings, and that ordering is the whole reason this line is first. The settings load
    // emits the D1-16 version note and any clamp or migration line, and those are precisely what a
    // user opens the log pane to read; a buffer built after them would start at the line that says
    // everything is fine.
    logBuffer_ = std::make_unique<core::LogBuffer>();
    applyLoggingSettings();

    settings_ = std::make_unique<core::Settings>(
        options_.settingsPath.isEmpty() ? core::Settings::defaultFilePath() : options_.settingsPath);

    // THE ROLLING FILE, before the version note below rather than after it. `logging/retainFiles`
    // has been a declared key with no reader since T5; this is the reader. It is created here
    // rather than in main.cpp because the retention count is a setting, and `Settings` is the
    // first thing this constructor builds.
    if (!options_.logDirectory.isEmpty()) {
        LogFile::Options fileOptions;
        fileOptions.directory   = options_.logDirectory;
        fileOptions.retainFiles = settings_->get(core::keys::logging::retainFiles);
        logFile_ = std::make_unique<LogFile>(std::move(fileOptions));
    }

    // Again, now that `Settings` and the file exist: the first call above could only install the
    // fan-out over the buffer, since the level, the subsystem mask and the retention count had not
    // been read yet. Calling it twice is cheaper than a second function that installs half of the
    // same sink.
    applyLoggingSettings();

    // Braced: RAWPAGE_LOG expands to an if/else, so an unbraced `if` above it is a dangling else
    // that -Wall reports and -Werror would refuse in core/.
    if (logFile_ && logFile_->isOpen()) {
        // A SESSION BANNER, and it is not decoration. Everything logged before this point -- most
        // importantly `CrashHandler::install()`'s build id -- reached the console and could not
        // reach the file, because the retention count is a setting and `Settings` did not exist
        // yet. A support bundle whose log cannot say which binary produced it is a bundle nobody
        // can symbolize a dump against, so the build id is restated here, where the file starts.
        RAWPAGE_LOG_INFO(LogSubsystem::Ui)
            << "session: RawPage" << QLatin1String(RAWPAGE_VERSION) << "buildId"
            << CrashHandler::buildId() << "Qt" << QLatin1String(qVersion());
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "log file:" << logFile_->filePath();
    }
    settingsSubscription_ = settings_->subscribe([this](const core::Settings::Change& change) {
        if (change.group == core::SettingsGroup::Logging) applyLoggingSettings();
        if (change.group == core::SettingsGroup::PerformanceAndCache) {
            applyPerformanceSettings();
            applyPowerThrottle();
        }
        if (change.group == core::SettingsGroup::Search) applySearchSettings();
    });

    // D1-16 in both directions, said out loud at startup. "Your preferences did not take effect"
    // is otherwise indistinguishable from "your preferences file was written by a newer build and
    // is deliberately being left alone", and only one of those is a bug.
    const char* const versionNote =
        settings_->writesSuppressed() ? " (written by a newer build -- preserved, not rewritten)"
        : settings_->wasMigrated()    ? " (migrated to the current schema)"
                                      : "";
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "settings:" << settings_->filePath() + QLatin1String(versionNote);

    recentFiles_ = std::make_unique<core::RecentFiles>(*settings_);

    // THE SESSION FILE, read here and written by `app/Application` at quit (S4 T13, D4-9). Loading
    // it in the constructor rather than at the restore call site is what lets `--list-actions` and
    // the other composing diagnostics answer without a window, and it is also what makes the ONE
    // log line about an unreadable session appear where every other startup line does.
    //
    // A LOAD NEVER FAILS -- `core/settings/SessionState.h` says why at length, and the short form
    // is that a truncated write, a newer schema or a directory in the way each yields an empty
    // session and a product that starts.
    sessionState_ = std::make_unique<core::SessionState>(
        options_.sessionPath.isEmpty() ? core::SessionState::defaultFilePath()
                                       : options_.sessionPath);
    // The report is deliberately DROPPED here: `load()` has already written the one line that names
    // what was wrong with the file, and a second line restating it from this side would be the same
    // fact logged twice -- which is how a log stops being read.
    static_cast<void>(sessionState_->load());

    // THE CUSTOM-STAMP LIBRARY (S6 T10, D6-16), loaded here for the session file's reason: one log line at
    // startup names each stamp file that could not be read, and the rest of the library loads.
    if (!options_.stampRoot.isEmpty()) {
        stamps_ = std::make_unique<core::ProfileStore>(options_.stampRoot);
        stamps_->load();
        RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "stamps:" << stamps_->root() << static_cast<int>(stamps_->stamps().size()) << "custom";
        for (const QString& damaged : stamps_->damaged())
            RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "stamps: could not read" << damaged << "-- skipped";
    }

    actions_     = std::make_unique<core::ActionRegistry>();

    // Defaults come from KeyBindingDefaults.def, which is Features.md §8 in machine-readable form;
    // the per-user layer comes from settings.ini on top of it. Importing REPORTS its count rather
    // than assuming success, because the interesting case is the one that drops entries.
    keyBindings_ = std::make_unique<core::KeyBindingStore>();
    const std::vector<core::KeyBindingStore::OverrideEntry> overrides = settings_->shortcutOverrides();

    // `importOverrides` RETURNS HOW MANY IT DROPPED, which its header says and this line read
    // backwards until 2026-08-31 (issue I-51): a session that applied the user's single remap
    // perfectly logged "0 of 1 user overrides applied". The number was right and the sentence was
    // its opposite, which is worse than no line at all -- it is a line that sends whoever reads it
    // hunting a defect that is not there, and it did.
    droppedOverrides_ = keyBindings_->importOverrides(overrides);
    if (!overrides.empty() || settings_->droppedShortcutKeyCount() > 0) {
        RAWPAGE_LOG_INFO(LogSubsystem::Ui)
            << "shortcuts:" << static_cast<int>(overrides.size() - droppedOverrides_) << "of"
            << static_cast<int>(overrides.size()) << "user overrides applied;"
            << static_cast<int>(droppedOverrides_) << "dropped;"
            << static_cast<int>(settings_->droppedShortcutKeyCount())
            << "keys named an action or context that no longer exists";
    }

    // THE ONLY createBackend() CALL IN THE PROGRAM (Stage 2 T1), and the second half of what makes
    // flow A's two factory lines real. Like the platform bundle it logs its own interface census --
    // which read "0 of 7 interfaces implemented" from T1 until T9 implemented two of them. That
    // line is the point: a build that cannot open a document should say so in its log rather than
    // leave a caller to find out from an empty result (D2-7, convention 6).
    //
    // **IT IS IN `Services` AS OF T9**, and it arrived with its consumer exactly as the note here
    // said it would: `MainWindow::openFiles()` now asks the backend whether a file is a PDF instead
    // of looking at the suffix (guide case A-47). A service handed to every widget ahead of the
    // first widget that reads it is the shape Stage 1 kept finding (I-34, I-42, I-46), and waiting
    // is what avoided it.
    //
    // The census read "2 of 7 interfaces implemented" -- `IDocumentBackend` and `IPageRasterizer` --
    // until Stage 3 T4 added `MutationSink`. The line in the log is the count; read it there.
    backend_ = pdf::createBackend();
    // Stage 8c T2 (D8c-3): the faces drawn text is set in, lent by the backend as bytes. Nothing is read here: a face
    // is loaded the first time a character asks for it.
    faces_ = std::make_unique<core::text::FaceLibrary>(backend_->fontSource());
    // S9 T7 (D9-13): the one script thread. Every window is gone before this object is, so every document's runtime has
    // been posted its destruction before the thread drains and joins.
    scripts_ = std::make_unique<core::forms::ScriptThread>();
    // Stage 8c T6 (D8c-4): the same library is what a typed comment's layout draws from, so the editor's refusal, the
    // box's fitting and the appearance all see one set of faces. Uninstalled in the destructor, before `faces_` goes.
    core::setTypedTextFaces(faces_.get());

    // --- The render pipeline (Stage 2 T13, configured from settings at T15) -------------------
    // One cache and one scheduler for the process. Both are `core/` types and neither knows what
    // an engine is: the scheduler is handed a FACTORY, and what it makes is the adapter above.
    //
    // **THE CAPS COME FROM THE TABLE, not from the struct's own initializers.** T15 moved those
    // defaults into `SettingsKeys.def` rows, and rule 2 says a default lives in exactly one place --
    // so reading them here is what makes that true rather than aspirational.
    core::render::RenderCache::Config cacheConfig;
    cacheConfig.memoryCapBytes = megabytes(settings_->get(core::keys::performance::tileCacheMB));
    cacheConfig.diskCapBytes = megabytes(settings_->get(core::keys::performance::diskCacheMB));
    renderCache_ = std::make_unique<core::render::RenderCache>(cacheConfig);

    // The disk tier is installed only when the setting asks for one, and the setting DEFAULTS TO
    // ZERO -- D2-14 is explicit that whether it earns its place is a MEASUREMENT T18 makes over the
    // corpus, and a tier switched on by default would make that measurement about itself.
    // Choosing the directory is `app/`'s job: `core/` does not name a user's folders.
    if (cacheConfig.diskCapBytes > 0) {
        renderCache_->setDiskTier(std::make_unique<core::render::DiskTileStore>(
            diskCacheDirectory(), cacheConfig.diskCapBytes));
    }

    core::render::RenderScheduler::Config schedulerConfig;

    // ONE by default, and that is I-05's answer rather than a placeholder. The row exists because
    // T18 re-measures A2 through this pipeline and must be able to walk the count without a
    // rebuild; **it takes effect at the next launch**, because a worker pool's threads are made
    // once and resizing one at runtime is a feature nothing has asked for.
    schedulerConfig.workerCount = settings_->get(core::keys::performance::renderWorkers);

    // Stage 5 T2 (D5-3): the SAME thread extracts text, through the second factory -- one engine
    // thread with two kinds of job, so PDFium's single-threadedness stays structural.
    renderScheduler_ = std::make_unique<core::render::RenderScheduler>(
        [backend = backend_.get()]() -> std::unique_ptr<core::IPageRasterizer> {
            return std::make_unique<BackendRasterizer>(*backend);
        },
        [backend = backend_.get()]() -> std::unique_ptr<core::ITextExtractor> {
            return std::make_unique<BackendTextExtractor>(*backend);
        },
        renderCache_.get(), schedulerConfig);

    // THE PUMP, AND THERE IS EXACTLY ONE OF IT. `RenderScheduler::setWakeHandler` REPLACES rather
    // than chains -- `core/Log.h`'s single sink in a second disguise (convention 18) -- so a
    // `PageView` that installed its own would silence every other view the moment a second tab
    // opened. The composition root owns it, and `deliverReady()` fans out to every subscriber.
    //
    // The wake is called FROM A WORKER and must not touch the scheduler, so all it does is post.
    pumpAlive_ = std::make_shared<bool>(true);
    renderScheduler_->setWakeHandler(
        [scheduler = renderScheduler_.get(), alive = std::weak_ptr<bool>(pumpAlive_)] {
            if (QCoreApplication::instance() == nullptr) return;
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [scheduler, alive] {
                    // The flag is what makes a post that outlived this object harmless rather
                    // than a use-after-free on a scheduler that no longer exists.
                    if (alive.expired()) return;
                    scheduler->deliverReady();
                },
                Qt::QueuedConnection);
        });

    // WHERE EXTRACTED TEXT LIVES (Stage 5 T6, D5-4): after the scheduler, whose text jobs feed it, and
    // destroyed before it (the destructor). Its budget is `search/indexCacheMB`.
    documentIndex_ = std::make_unique<core::text::DocumentIndex>(*renderScheduler_);
    // Stage 5 T8 (D5-12): the four other content classes, read through the backend's one facade reader. The
    // index runs this ON THE ENGINE THREAD, as a scheduler task; the backend outlives the scheduler.
    documentIndex_->setUnitReader(
        [backend = backend_.get()](core::DocumentHandle handle, int part, std::vector<core::text::SearchUnit>& into) {
            return backend->searchUnits(handle, part, into);
        });
    // Stage 6 T12 (D6-14): a page's paths, what a measurement snaps to -- the same arrangement, read once per page.
    documentIndex_->setGeometryReader([backend = backend_.get()](core::DocumentHandle handle, int page, core::PageGeometry& into) {
        return backend->pageGeometry(handle, page, into);
    });
    applySearchSettings();

    // THE SEARCH (Stage 5 T7), with ITS OWN pump: its workers finish off the UI thread and say so through a
    // wake handler that only posts, exactly as the scheduler's does -- and the same life flag makes a post
    // still in Qt's queue after teardown harmless.
    searchEngine_ = std::make_unique<core::text::SearchEngine>(*documentIndex_);
    searchEngine_->setWakeHandler(
        [engine = searchEngine_.get(), alive = std::weak_ptr<bool>(pumpAlive_)] {
            if (QCoreApplication::instance() == nullptr) return;
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [engine, alive] {
                    if (alive.expired()) return;
                    engine->deliverReady();
                },
                Qt::QueuedConnection);
        });

    if (options_.createPlatform) {
        // THE ONLY createPlatform() CALL IN THE PROGRAM. It logs its own interface census.
        platform_ = platform::createPlatform();

        // THE BATTERY THROTTLE, and this is the wire T12 built the interface for and deliberately
        // did not connect -- because until `performance/throttleOnBattery` and
        // `performance/renderWorkers` existed there was no configuration in which the limit could
        // differ, and a code path no configuration can exercise is a path that rots.
        //
        // The subscription outlives nothing: `IPowerSession` belongs to the platform bundle this
        // object owns, and both die here. `IPowerSession` has no `unsubscribe`, which is the same
        // gap `IDisplayTopology` has -- and it is safe HERE and only here, because the subscriber
        // and the subscribed-to have exactly the same lifetime. A widget doing this would be
        // convention 10's bug.
        if (platform_->powerSession) {
            const core::Status subscribed = platform_->powerSession->subscribe(
                [this](platform::IPowerSession::Event) { applyPowerThrottle(); });
            if (!subscribed) {
                RAWPAGE_LOG_WARNING(LogSubsystem::Ui)
                    << "power: throttle not wired --" << subscribed.error().messageKey;
            }
        }
        applyPowerThrottle();

        // THE FONT HOOK (Stage 2 T16). Installed here because this is where both halves exist at
        // once: the platform bundle owns the resolver and `pdf/render/` owns the engine, and
        // `app/` is the only layer permitted to name either concretely.
        //
        // ORDER IS LOAD-BEARING IN BOTH DIRECTIONS. It goes in AFTER the bundle is built, because
        // the bridge borrows the resolver rather than owning it; and `uninstall()` runs in the
        // destructor BEFORE the bundle is destroyed, because PDFium keeps the pointer and calls
        // back into it while rendering. A hook left installed over a freed resolver is a
        // use-after-free inside the engine, reported as a crash in a stack frame nobody recognizes.
        //
        // A failure here is NOT fatal and is deliberately not treated as one: without the hook,
        // PDFium substitutes with its own internal policy exactly as it did before T16. The page
        // still renders; what is lost is our say in which face it uses and the log line naming it,
        // which is why this warns rather than refusing to start.
        if (platform_->fontResolver) {
            const core::Status hooked =
                pdf::render::FontResolverBridge::install(*platform_->fontResolver);
            if (!hooked) {
                RAWPAGE_LOG_WARNING(LogSubsystem::Ui)
                    << "font: substitution stays with the engine --" << hooked.error().messageKey;
            }
        }
    } else {
        // An empty bundle rather than a null pointer: every member is already null, which is the
        // vocabulary platform/platform.h defines for "not available", so a caller needs no second
        // way to ask.
        platform_ = std::make_unique<platform::Platform>();
    }
}

CompositionRoot::~CompositionRoot()
{
    // Stage 8c T6: no layout draws from `faces_` once this begins (see its install above).
    core::setTypedTextFaces(nullptr);
    // THE RENDER PIPELINE GOES FIRST, and the order inside it matters twice over. Dropping the
    // wake handler stops new posts; releasing `pumpAlive_` makes any post already in Qt's queue a
    // no-op; destroying the scheduler joins its worker, which is what guarantees no thread is
    // inside `BackendRasterizer` or `BackendTextExtractor` -- and therefore inside the backend -- when the backend is
    // destroyed further down.
    // THE SEARCH, THEN THE TEXT INDEX, FIRST: the engine joins its workers and lets go of the index's
    // events; the index holds a subscription to the scheduler and tickets on its queue. Every window that
    // used either is gone by now.
    if (searchEngine_) {
        searchEngine_->setWakeHandler(nullptr);
        searchEngine_.reset();
    }
    documentIndex_.reset();

    if (renderScheduler_) {
        renderScheduler_->setWakeHandler(nullptr);
        pumpAlive_.reset();
        renderScheduler_->cancelAll();
        renderScheduler_.reset();
    }
    renderCache_.reset();

    // THE FONT HOOK COMES OUT HERE, and the position between those two statements is the whole of
    // the correctness argument. PDFium holds a pointer to a callback table whose `MapFont` reads
    // `platform_->fontResolver`, and that resolver dies with the bundle when this object's members
    // are destroyed below. So it must come out BEFORE the bundle -- and AFTER the scheduler has
    // been joined, because `FPDF_SetSystemFontInfo` writes engine globals and a worker inside
    // `FPDF_RenderPageBitmap` may be reading them. Either half alone is a crash: too early is a
    // race on PDFium's globals, too late is a use-after-free on a resolver that is gone.
    pdf::render::FontResolverBridge::uninstall();

    // THE WRITE. `Settings` accumulates dirty keys and commits them on sync(), which nothing called
    // until T8 -- so before this line the recent-files list and every preference were correct for
    // the life of the process and gone at the end of it (issue I-14). Found by running the flow,
    // not by reading it: a forwarded file appeared in the primary's log and not in settings.ini.
    //
    // Here rather than in Application::aboutToQuit because a secondary instance exits before any
    // event loop runs, and a diagnostic run exits before that. A process that changed nothing
    // writes nothing, so the cost of the wider placement is zero.
    // S6 T11 (D6-17): the session's opened attachments go -- before the platform bundle, whose delete it uses.
    emptyAttachmentFolder();

    if (const core::Status written = settings_->sync(); !written) {
        RAWPAGE_LOG_ERROR(LogSubsystem::Ui)
            << "settings: could not be saved --" << written.error().messageKey
            << written.error().context;
    }

    if (settingsSubscription_ != 0) settings_->unsubscribe(settingsSubscription_);

    // Put the unfiltered sink back. This is no longer only about a stale mask: the fan-out lambda
    // holds RAW POINTERS to the buffer and the log file, both of which are members about to be
    // destroyed, so leaving it installed would be a use-after-free on the next line that logs --
    // and the next line that logs during teardown is the one that says why teardown failed.
    core::setLogSink(options_.baseSink ? options_.baseSink : core::LogSink{});
}

Services CompositionRoot::services()
{
    Services services{*settings_,      *recentFiles_,  *actions_,         *keyBindings_,
                      *logBuffer_,     *backend_,      *renderScheduler_, *renderCache_,
                      *documentIndex_, *searchEngine_, *platform_,        options_.recoveryRoot,
                      loginName(),     stamps_.get()};
    // S6 T11 (D6-17): the session folder an opened attachment is written into, and how it reaches the shell.
    services.attachmentRoot = options_.attachmentRoot;
    services.faces = faces_.get();   // S8c T2 (D8c-3)
    services.scripts = scripts_.get();   // S9 T7 (D9-13)
    // S7 T12 (D7-12): and a link's web address -- one `core::followableUri` passed, `http`, `https`, `ftp` or `mailto` --
    // as the address it is; anything else is a file. A drive letter is a one-letter scheme to `QUrl`, so it stays a file.
    services.openExternally = options_.openExternally ? options_.openExternally : [](const QString& path) {
        const QUrl url(path, QUrl::StrictMode);
        const QString scheme = url.scheme().toLower();
        if (url.isValid() && (scheme == QLatin1String("http") || scheme == QLatin1String("https") || scheme == QLatin1String("ftp")
                              || scheme == QLatin1String("mailto")))
            return QDesktopServices::openUrl(url);
        return QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    };
    return services;
}

void CompositionRoot::emptyAttachmentFolder()
{
    // D6-17: every file an open put here goes at a clean quit -- through `IDurableFiles::removeFile`, the delete
    // the platform already owns, so no waiver -- and each per-open folder and the session folder after it. A file
    // another program still holds open is left, and said.
    const QString root = options_.attachmentRoot;
    if (root.isEmpty() || !QFileInfo(root).isDir()) return;
    platform::IDurableFiles* durable = platform_ ? platform_->durableFiles.get() : nullptr;
    if (durable == nullptr) return;
    int removed = 0;
    QStringList kept;
    QDirIterator files(root, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QString path = files.next();
        if (durable->removeFile(path)) ++removed;
        else kept << path;
    }
    QDirIterator folders(root, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    QStringList subfolders;
    while (folders.hasNext()) subfolders << folders.next();
    std::sort(subfolders.begin(), subfolders.end(), [](const QString& a, const QString& b) { return a.size() > b.size(); });
    for (const QString& folder : subfolders) QDir().rmdir(folder);
    QDir().rmdir(root);
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "attachments: emptied the session folder" << root << "--" << removed << "removed";
    if (!kept.isEmpty()) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "attachments: still in use, left in place:" << kept.join(QStringLiteral(", "));
    }
}

QString CompositionRoot::loginName() const
{
    if (!options_.loginName.isEmpty()) return options_.loginName;
    // Windows' own name for the signed-in account, and the POSIX one for the portable builds of `app/`.
    const QString windows = qEnvironmentVariable("USERNAME");
    return windows.isEmpty() ? qEnvironmentVariable("USER") : windows;
}

void CompositionRoot::applySearchSettings()
{
    if (!documentIndex_ || !settings_) return;
    documentIndex_->setBudgetBytes(megabytes(settings_->get(core::keys::search::indexCacheMB)));
}

void CompositionRoot::applyPerformanceSettings()
{
    if (!renderCache_ || !settings_) return;

    renderCache_->setMemoryCapacityBytes(
        megabytes(settings_->get(core::keys::performance::tileCacheMB)));

    const std::size_t diskBytes = megabytes(settings_->get(core::keys::performance::diskCacheMB));
    if (diskBytes > 0 && renderCache_->diskTier() == nullptr) {
        // TURNED ON WHILE RUNNING. The tier is created empty, which is what it would be on a fresh
        // launch anyway -- `DiskTileStore` empties its directory on construction, because it does
        // not claim to survive a restart.
        renderCache_->setDiskTier(
            std::make_unique<core::render::DiskTileStore>(diskCacheDirectory(), diskBytes));
    } else {
        renderCache_->setDiskCapacityBytes(diskBytes);
    }
}

void CompositionRoot::applyPowerThrottle()
{
    if (!renderScheduler_ || !settings_ || !platform_) return;

    const int workers = renderScheduler_->activeWorkerLimit();
    Q_UNUSED(workers);

    const int configured = settings_->get(core::keys::performance::renderWorkers);
    const bool throttle = settings_->get(core::keys::performance::throttleOnBattery);

    // `isOnBattery()` is FALSE on a machine with no battery as well as on one running from the
    // mains -- `platform/win/WinPowerSession` keeps the two apart on purpose, and the consequence
    // here is that a desktop simply never throttles rather than needing a second question.
    const bool onBattery =
        throttle && platform_->powerSession && platform_->powerSession->isOnBattery();

    // HALVED, AND NEVER BELOW ONE. `setActiveWorkerLimit` clamps to `[1, workerCount]` itself; the
    // clamp is restated in the arithmetic because a viewer that stopped rendering on battery is a
    // viewer that looks broken, and that is worth being true in two places.
    const int limit = onBattery ? std::max(1, configured / 2) : configured;
    renderScheduler_->setActiveWorkerLimit(limit);
}

void CompositionRoot::applyLoggingSettings()
{
    // Called once before `Settings` exists (to install the fan-out) and again after it does, and
    // whenever a `logging/` key changes. Both halves have to survive being run with no settings.
    core::LogSubsystemMask mask = core::LogSubsystemMask::all();
    if (settings_) {
        core::setLogThreshold(settings_->get(core::keys::logging::level));

        // core/Log.h filters by LEVEL only; the subsystem mask is applied here, in the sink,
        // because core/ has no configuration of its own by design. The mask is captured BY VALUE
        // so a record emitted from a worker thread reads a consistent snapshot rather than racing
        // a settings edit.
        mask = settings_->get(core::keys::logging::subsystems);
    }

    // ONE SINK, FANNING OUT. Everything that wants records is fed from here rather than by
    // chaining `setLogSink`, because chaining does not survive this function being called again --
    // which it is, on every logging settings change. `core/LogBuffer.h` states that reasoning at
    // length; this is the line that depends on it.
    core::setLogSink([mask, sink = options_.baseSink, buffer = logBuffer_.get(),
                      file = logFile_.get()](const core::LogRecordData& record) {
        if (!mask.contains(record.subsystem)) return;
        if (sink) sink(record);
        if (file) file->append(record);
        if (buffer) buffer->append(record);
    });
}

} // namespace rawpage::app
