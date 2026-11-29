#include "pdf/render/PdfiumInit.h"

#include "core/Log.h"

#include <fpdf_text.h>
#include <fpdfview.h>

#include <QByteArray>

#include <atomic>
#include <chrono>
#include <mutex>
#include <vector>

#ifndef RAWPAGE_PDFIUM_VERSION
// Never reached in a configured build -- cmake/PdfiumAssert.cmake defines this from the version it
// verified. The guard exists so that a hand-run compile of this file fails with a sentence rather
// than with an undefined macro three expansions deep.
#    error "RAWPAGE_PDFIUM_VERSION is not defined -- cmake/PdfiumAssert.cmake sets it (D2-3)"
#endif

namespace rawpage::pdf::render {
namespace {

using core::LogSubsystem;

std::mutex        g_mutex;
bool              g_initialized = false;
std::atomic<int>  g_initCount{0};

// A ONE-PAGE DOCUMENT, built once with a correct cross-reference table: a line in Helvetica -- one of the standard
// fourteen, so the engine draws its own copy and no font is substituted or asked of `FontResolverBridge` -- for the
// engine to load, draw and extract (`warmUp`).
QByteArray warmUpBytes()
{
    QByteArray pdf("%PDF-1.4\n");
    std::vector<qsizetype> offsets;
    const auto object = [&](const QByteArray& body) {
        offsets.push_back(pdf.size());
        pdf += QByteArray::number(static_cast<qlonglong>(offsets.size())) + " 0 obj\n" + body + "\nendobj\n";
    };
    const QByteArray content("BT /F1 10 Tf 2 8 Td (Aa) Tj ET");
    object("<< /Type /Catalog /Pages 2 0 R >>");
    object("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    object("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 48 24] /Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>");
    object("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    object("<< /Length " + QByteArray::number(content.size()) + " >>\nstream\n" + content + "\nendstream");
    const qsizetype xref = pdf.size();
    pdf += "xref\n0 " + QByteArray::number(static_cast<qlonglong>(offsets.size() + 1)) + "\n0000000000 65535 f \n";
    for (const qsizetype at : offsets) pdf += QByteArray::number(static_cast<qlonglong>(at)).rightJustified(10, '0') + " 00000 n \n";
    pdf += "trailer\n<< /Size " + QByteArray::number(static_cast<qlonglong>(offsets.size() + 1))
           + " /Root 1 0 R >>\nstartxref\n" + QByteArray::number(static_cast<qlonglong>(xref)) + "\n%%EOF\n";
    return pdf;
}

// WHAT THE ENGINE DOES ONCE A PROCESS, DONE AT START-UP AND NOT IN A DOCUMENT (Stage 7 guide I-08). Measured over
// `text-900.pdf` and `pages-900.pdf`: the first `FPDF_LoadPage` of a process took 3.0-3.4 ms where the second file's
// first took ~1.0 and a later page 0.2-0.4, and the first text page likewise -- so a folder search's first open held
// the engine, in ONE piece, as long as the run's longest extraction, and the case comparing the two was a coin. A page
// loaded, drawn and extracted here takes those costs before any document opens. Under the engine lock, as every engine
// call is; called from `ensure()`, which holds `g_mutex` -- nothing calls `ensure()` holding the engine lock. A failure
// is logged and not refused: what it costs is one piece of the first open, not the engine.
bool warmUp()
{
    static const QByteArray bytes = warmUpBytes();
    const std::lock_guard<EngineMutex> guard(engineLock());
    FPDF_DOCUMENT document = FPDF_LoadMemDocument64(bytes.constData(), static_cast<size_t>(bytes.size()), nullptr);
    if (document == nullptr) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Render) << "pdfium: the warm-up page did not open -- error"
                                                  << static_cast<int>(FPDF_GetLastError());
        return false;
    }
    bool done = false;
    if (FPDF_PAGE page = FPDF_LoadPage(document, 0); page != nullptr) {
        if (FPDF_BITMAP bitmap = FPDFBitmap_Create(48, 24, 0); bitmap != nullptr) {
            FPDFBitmap_FillRect(bitmap, 0, 0, 48, 24, 0xFFFFFFFF);
            FPDF_RenderPageBitmap(bitmap, page, 0, 0, 48, 24, 0, FPDF_ANNOT);
            FPDFBitmap_Destroy(bitmap);
            done = true;
        }
        if (FPDF_TEXTPAGE text = FPDFText_LoadPage(page); text != nullptr) {
            done = done && FPDFText_CountChars(text) == 2;
            FPDFText_ClosePage(text);
        } else {
            done = false;
        }
        FPDF_ClosePage(page);
    }
    FPDF_CloseDocument(document);
    if (!done) {
        RAWPAGE_LOG_WARNING(LogSubsystem::Render) << "pdfium: the warm-up page was not drawn and extracted whole";
    }
    return done;
}

} // namespace

core::Status ensure()
{
    // A lock rather than std::call_once, because `shutdown()` can put the state back and call_once
    // is a one-way latch: the flag cannot be reset, so a second `ensure()` after a `shutdown()`
    // would silently do nothing and hand every later call a library that is not there. The lock is
    // taken once per call and the whole body is a boolean test after the first time.
    const std::lock_guard<std::mutex> guard(g_mutex);
    if (g_initialized) return core::Status{};

    // Version 2 of the config struct, with the V8 fields left null. They are meaningful only in a
    // V8-enabled build, and PA-4 in cmake/PdfiumAssert.cmake asserts this is not one -- so passing
    // an isolate here would be describing an engine we deliberately did not fetch.
    FPDF_LIBRARY_CONFIG config{};
    config.version           = 2;
    config.m_pUserFontPaths  = nullptr;   // font resolution is ours, through IFontResolver (T16)
    config.m_pIsolate        = nullptr;
    config.m_v8EmbedderSlot  = 0;

    FPDF_InitLibraryWithConfig(&config);

    // PDFium's initializer returns void, so "did it work" has to be asked another way: the error
    // slot is cleared by a successful start-up, and a library that failed to come up reports it
    // here. This is thin evidence and it is the only evidence the C API offers -- which is worth
    // knowing rather than dressing up.
    const unsigned long error = FPDF_GetLastError();
    if (error != FPDF_ERR_SUCCESS) {
        RAWPAGE_LOG_ERROR(LogSubsystem::Render)
            << "pdfium: FPDF_InitLibraryWithConfig reported error" << static_cast<int>(error);
        return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.engine.initFailed"),
                           QString::number(static_cast<qulonglong>(error))};
    }

    g_initialized = true;
    g_initCount.fetch_add(1, std::memory_order_relaxed);

    RAWPAGE_LOG_INFO(LogSubsystem::Render)
        << "pdfium: initialized, version" << version() << "(V8 off, XFA off)";
    (void)warmUp();
    return core::Status{};
}

bool isInitialized()
{
    const std::lock_guard<std::mutex> guard(g_mutex);
    return g_initialized;
}

int initializationCount()
{
    return g_initCount.load(std::memory_order_relaxed);
}

void shutdown()
{
    const std::lock_guard<std::mutex> guard(g_mutex);
    if (!g_initialized) return;
    FPDF_DestroyLibrary();
    g_initialized = false;
    RAWPAGE_LOG_DEBUG(LogSubsystem::Render) << "pdfium: destroyed";
}

namespace {
thread_local std::uint64_t t_engineWaitNs = 0;
}

void EngineMutex::lock()
{
    std::unique_lock<std::mutex> guard(state_);
    const std::uint64_t ticket = nextTicket_++;
    if (serving_ != ticket) {
        // HELD AT THE ASK: the wait is this thread's, and counted (`engineLockWaitNs`, Stage 7 guide I-39).
        const auto asked = std::chrono::steady_clock::now();
        turn_.wait(guard, [this, ticket] { return serving_ == ticket; });
        t_engineWaitNs += static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - asked).count());
    }
    owner_.store(std::this_thread::get_id());
}

std::uint64_t engineLockWaitNs() noexcept
{
    return t_engineWaitNs;
}

bool EngineMutex::try_lock()
{
    const std::lock_guard<std::mutex> guard(state_);
    if (serving_ != nextTicket_) return false;   // held, or someone is already waiting
    ++nextTicket_;
    owner_.store(std::this_thread::get_id());
    return true;
}

void EngineMutex::unlock()
{
    {
        const std::lock_guard<std::mutex> guard(state_);
        owner_.store(std::thread::id{});
        ++serving_;
    }
    // ALL, because the next ticket's holder is one particular waiter and a condition variable
    // cannot wake a chosen thread. The others re-check and sleep; with one render worker and at
    // most one other caller there are rarely others.
    turn_.notify_all();
}

bool EngineMutex::heldByCurrentThread() const noexcept
{
    return owner_.load() == std::this_thread::get_id();
}

EngineMutex& engineLock()
{
    // A function-local static, so its construction order cannot matter and it is never destroyed
    // before a worker that is still holding it. Deliberately NOT the same mutex as `g_mutex`
    // above: that one guards initialization and is taken briefly, while this one is held across a
    // whole render and would make `ensure()` wait behind an unrelated tile.
    static EngineMutex lock;
    return lock;
}

namespace {
std::atomic<long long> g_unlockedEntries{0};
}

void requireEngineLock() noexcept
{
    if (!engineLock().heldByCurrentThread()) g_unlockedEntries.fetch_add(1);
}

long long unlockedEngineEntries() noexcept
{
    return g_unlockedEntries.load();
}

QLatin1String version()
{
    return QLatin1String(RAWPAGE_PDFIUM_VERSION);
}

} // namespace rawpage::pdf::render
