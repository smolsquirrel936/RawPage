#include "platform/win/WinOfficeBridge.h"

#include "core/Log.h"
#include "core/WorkerThread.h"

#include <QDir>
#include <QFileInfo>

#include <windows.h>
#include <oleauto.h>
#include <tlhelp32.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rawpage::platform::win {
namespace {

using core::Error;
using core::ErrorCode;

constexpr int kWdFormatRtf = 6;
constexpr int kWdFormatXmlDocument = 12;
constexpr int kWdAlertsNone = 0;
constexpr int kForceDisable = 3;   // msoAutomationSecurityForceDisable
constexpr int kDoNotSaveChanges = 0;

Error failure(const char* key, const QString& context = {})
{
    return Error{ErrorCode::IoFailure, QLatin1String(key), context};
}

const wchar_t* wide(const QString& text)
{
    return reinterpret_cast<const wchar_t*>(text.utf16());
}

// Word itself, and the converter it asks the system for when it opens a PDF (Stage 8 guide I-64, `DW-6`).
constexpr const wchar_t* kWord = L"WINWORD.EXE";
constexpr const wchar_t* kConverter = L"PDFREFLOW.EXE";

std::set<DWORD> processesNamed(const wchar_t* image)
{
    std::set<DWORD> out;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
        if (lstrcmpiW(entry.szExeFile, image) == 0) out.insert(entry.th32ProcessID);
    CloseHandle(snapshot);
    return out;
}

std::vector<DWORD> appearedSince(const wchar_t* image, const std::set<DWORD>& before)
{
    std::vector<DWORD> out;
    for (const DWORD pid : processesNamed(image))
        if (before.count(pid) == 0U) out.push_back(pid);
    return out;
}

// Ends a process this run started, waiting for it to be gone; answers whether it is.
bool endProcess(DWORD pid)
{
    HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
    if (process == nullptr) return true;   // already gone
    TerminateProcess(process, 1);
    const bool gone = WaitForSingleObject(process, 10000) == WAIT_OBJECT_0;
    CloseHandle(process);
    return gone;
}

bool waitGone(DWORD pid, DWORD milliseconds)
{
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (process == nullptr) return true;
    const bool gone = WaitForSingleObject(process, milliseconds) == WAIT_OBJECT_0;
    CloseHandle(process);
    return gone;
}

// --- IDispatch by name ---------------------------------------------------------------------------------------------

class Variant {
public:
    Variant() { VariantInit(&value_); }
    explicit Variant(bool flag) : Variant()
    {
        value_.vt = VT_BOOL;
        value_.boolVal = flag ? VARIANT_TRUE : VARIANT_FALSE;
    }
    explicit Variant(int number) : Variant()
    {
        value_.vt = VT_I4;
        value_.lVal = number;
    }
    explicit Variant(const QString& text) : Variant()
    {
        value_.vt = VT_BSTR;
        value_.bstrVal = SysAllocString(wide(text));
    }
    ~Variant() { VariantClear(&value_); }
    Variant(const Variant&) = delete;
    Variant& operator=(const Variant&) = delete;
    VARIANT* get() { return &value_; }
    IDispatch* dispatch() const { return value_.vt == VT_DISPATCH ? value_.pdispVal : nullptr; }

private:
    VARIANT value_;
};

struct Outcome {
    HRESULT result = S_OK;
    QString description;   // Word's own words, when it gave any
};

// `object.name(named arguments...)`, or a property get or put. The arguments go by NAME, so their order is not Word's.
Outcome invoke(IDispatch* object, const wchar_t* name, WORD flags, std::vector<std::pair<const wchar_t*, Variant*>> named,
               VARIANT* result = nullptr)
{
    std::vector<LPOLESTR> names;
    names.push_back(const_cast<LPOLESTR>(name));
    for (const auto& argument : named) names.push_back(const_cast<LPOLESTR>(argument.first));
    std::vector<DISPID> ids(names.size());
    Outcome outcome;
    outcome.result = object->GetIDsOfNames(IID_NULL, names.data(), static_cast<UINT>(names.size()), LOCALE_USER_DEFAULT, ids.data());
    if (FAILED(outcome.result)) {
        outcome.description = QStringLiteral("no member %1").arg(QString::fromWCharArray(name));
        return outcome;
    }
    std::vector<VARIANT> arguments;
    std::vector<DISPID> argumentIds;
    for (std::size_t i = 0; i < named.size(); ++i) {
        arguments.push_back(*named[i].second->get());
        argumentIds.push_back(ids[i + 1]);
    }
    if ((flags & DISPATCH_PROPERTYPUT) != 0) argumentIds = {DISPID_PROPERTYPUT};
    DISPPARAMS parameters{arguments.empty() ? nullptr : arguments.data(), argumentIds.empty() ? nullptr : argumentIds.data(),
                          static_cast<UINT>(arguments.size()), static_cast<UINT>(argumentIds.size())};
    EXCEPINFO exception{};
    UINT bad = 0;
    outcome.result = object->Invoke(ids[0], IID_NULL, LOCALE_USER_DEFAULT, flags, &parameters, result, &exception, &bad);
    if (outcome.result == DISP_E_EXCEPTION) {
        if (exception.pfnDeferredFillIn != nullptr) exception.pfnDeferredFillIn(&exception);
        if (exception.bstrDescription != nullptr) outcome.description = QString::fromWCharArray(exception.bstrDescription);
        if (exception.scode != 0) outcome.result = exception.scode;
    }
    SysFreeString(exception.bstrDescription);
    SysFreeString(exception.bstrSource);
    SysFreeString(exception.bstrHelpFile);
    return outcome;
}

QString describe(const Outcome& outcome, const char* step)
{
    return QStringLiteral("%1: 0x%2%3")
        .arg(QLatin1String(step))
        .arg(static_cast<unsigned long>(outcome.result), 8, 16, QLatin1Char('0'))
        .arg(outcome.description.isEmpty() ? QString() : QStringLiteral(" ") + outcome.description);
}

// The whole conversion, on its own thread and apartment. Answers empty on success, or why not.
QString convertOnThisThread(const QString& pdf, const QString& target, int format)
{
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) return QStringLiteral("CoInitializeEx: 0x%1").arg(static_cast<unsigned long>(initialized), 8, 16, QLatin1Char('0'));
    QString why;
    IDispatch* word = nullptr;
    {
        CLSID clsid{};
        HRESULT hr = CLSIDFromProgID(L"Word.Application", &clsid);
        if (SUCCEEDED(hr)) hr = CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_IDispatch, reinterpret_cast<void**>(&word));
        if (FAILED(hr) || word == nullptr) {
            why = QStringLiteral("CoCreateInstance: 0x%1").arg(static_cast<unsigned long>(hr), 8, 16, QLatin1Char('0'));
        } else {
            Variant off(false);
            Variant none(kWdAlertsNone);
            Variant forceDisable(kForceDisable);
            invoke(word, L"Visible", DISPATCH_PROPERTYPUT, {{L"", &off}});
            invoke(word, L"DisplayAlerts", DISPATCH_PROPERTYPUT, {{L"", &none}});
            invoke(word, L"AutomationSecurity", DISPATCH_PROPERTYPUT, {{L"", &forceDisable}});
            Variant documents;
            Outcome step = invoke(word, L"Documents", DISPATCH_PROPERTYGET, {}, documents.get());
            if (FAILED(step.result) || documents.dispatch() == nullptr) {
                why = describe(step, "Documents");
            } else {
                Variant file(QDir::toNativeSeparators(pdf));
                Variant no(false);
                Variant yes(true);
                Variant opened;
                step = invoke(documents.dispatch(), L"Open", DISPATCH_METHOD,
                              {{L"FileName", &file}, {L"ConfirmConversions", &no}, {L"ReadOnly", &yes}, {L"AddToRecentFiles", &no},
                               {L"Visible", &no}, {L"OpenAndRepair", &no}, {L"NoEncodingDialog", &yes}},
                              opened.get());
                if (FAILED(step.result) || opened.dispatch() == nullptr) {
                    why = describe(step, "Documents.Open");
                } else {
                    Variant out(QDir::toNativeSeparators(target));
                    Variant fileFormat(format);
                    step = invoke(opened.dispatch(), L"SaveAs2", DISPATCH_METHOD, {{L"FileName", &out}, {L"FileFormat", &fileFormat},
                                                                                   {L"AddToRecentFiles", &no}});
                    if (FAILED(step.result)) why = describe(step, "SaveAs2");
                    Variant discard(kDoNotSaveChanges);
                    invoke(opened.dispatch(), L"Close", DISPATCH_METHOD, {{L"SaveChanges", &discard}});
                }
            }
            Variant discard(kDoNotSaveChanges);
            invoke(word, L"Quit", DISPATCH_METHOD, {{L"SaveChanges", &discard}});
            word->Release();
        }
    }
    CoUninitialize();
    return why;
}

} // namespace

bool WinOfficeBridge::isAvailable(Application application) const
{
    if (application != Application::Word) return false;
    CLSID clsid{};
    return SUCCEEDED(CLSIDFromProgID(L"Word.Application", &clsid));
}

Result<QString> WinOfficeBridge::convertToPdf(const QString&, Application)
{
    // Stage 12's import direction: not built.
    return Error{ErrorCode::Unsupported, QLatin1String("error.office.unavailable"), QString()};
}

Result<QString> WinOfficeBridge::convertFromPdf(const QString& pdfPath, Application application, const QString& targetPath,
                                                const Stopped& stopped)
{
    if (application != Application::Word || !isAvailable(application))
        return Error{ErrorCode::Unavailable, QLatin1String("error.office.unavailable"), QString()};
    const QString suffix = QFileInfo(targetPath).suffix().toLower();
    const int format = suffix == QLatin1String("docx") ? kWdFormatXmlDocument : suffix == QLatin1String("rtf") ? kWdFormatRtf : -1;
    if (format < 0) return Error{ErrorCode::Unsupported, QLatin1String("error.office.unsupportedFormat"), suffix};

    const std::set<DWORD> before = processesNamed(kWord);
    const std::set<DWORD> convertersBefore = processesNamed(kConverter);
    struct Shared {
        std::mutex mutex;
        std::condition_variable done;
        bool finished = false;
        QString why;
    } shared;
    core::WorkerThread worker([&shared, pdfPath, targetPath, format] {
        QString why = convertOnThisThread(pdfPath, targetPath, format);
        const std::lock_guard<std::mutex> lock(shared.mutex);
        shared.why = std::move(why);
        shared.finished = true;
        shared.done.notify_all();
    });
    bool timedOut = false;
    bool cancelled = false;
    {
        // In quarters of a second, so a person's Cancel is heard while Word works (I-59); the deadline is the backstop.
        const auto until = std::chrono::steady_clock::now() + deadline_;
        std::unique_lock<std::mutex> lock(shared.mutex);
        while (!shared.finished) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= until) {
                timedOut = true;
                break;
            }
            if (stopped) {
                lock.unlock();
                cancelled = stopped();
                lock.lock();
                if (cancelled && !shared.finished) break;
                cancelled = false;
            }
            shared.done.wait_for(lock, std::min<std::chrono::steady_clock::duration>(until - now, std::chrono::milliseconds(250)));
        }
    }
    if (timedOut || cancelled) {
        // Word first, then the converter it asked for: ended with Word, it would only be asked for again.
        const std::vector<DWORD> started = appearedSince(kWord, before);
        const std::vector<DWORD> converters = appearedSince(kConverter, convertersBefore);
        if (timedOut)
            RAWPAGE_LOG_WARNING(core::LogSubsystem::Batch) << "office: Word passed its deadline of" << static_cast<qint64>(deadline_.count())
                                                           << "ms; ending" << static_cast<int>(started.size()) << "Word process(es) and"
                                                           << static_cast<int>(converters.size()) << "converter(s)";
        else
            RAWPAGE_LOG_INFO(core::LogSubsystem::Batch) << "office: cancelled; ending" << static_cast<int>(started.size())
                                                        << "Word process(es) and" << static_cast<int>(converters.size()) << "converter(s)";
        for (const DWORD pid : started) endProcess(pid);
        for (const DWORD pid : converters) endProcess(pid);
    }
    worker.join();
    // No Word left: the one this run started has a few seconds to quit after `Quit`, then is ended. Then NO CONVERTER LEFT
    // (Stage 8 guide I-64): one that outlived its Word holds the scratch copy open, and nothing would ever end it.
    int convertersEnded = 0;
    for (const DWORD pid : appearedSince(kWord, before))
        if (!waitGone(pid, 5000)) endProcess(pid);
    for (const DWORD pid : appearedSince(kConverter, convertersBefore))
        if (!waitGone(pid, 5000)) {
            endProcess(pid);
            ++convertersEnded;
        }
    if (convertersEnded > 0) {
        RAWPAGE_LOG_INFO(core::LogSubsystem::Batch) << "office: ended" << convertersEnded << "converter(s) Word left running";
    }

    if (timedOut) return Error{ErrorCode::Cancelled, QLatin1String("error.office.timedOut"), QString::number(deadline_.count() / 1000)};
    // Whatever Word got as far as writing is in `pdf/ops/`'s scratch folder, which that layer empties: never the person's.
    if (cancelled) return Error{ErrorCode::Cancelled, QLatin1String("error.office.cancelled"), QString()};
    if (!shared.why.isEmpty()) return failure("error.office.failed", shared.why);
    if (!QFileInfo::exists(targetPath)) return failure("error.office.notWritten");
    return targetPath;
}

} // namespace rawpage::platform::win
