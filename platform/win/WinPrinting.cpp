#include "platform/win/WinPrinting.h"

#include "core/Log.h"

#include <windows.h>
#include <winspool.h>

#include <cwchar>
#include <string>

namespace rawpage::platform::win {

namespace {

using core::LogSubsystem;

constexpr std::size_t kBinNameLength = 24;   // `DC_BINNAMES`: each name a 24-character field, not always terminated

QString defaultPrinterName()
{
    DWORD size = 0;
    GetDefaultPrinterW(nullptr, &size);
    if (size == 0) return {};
    std::wstring buffer(size, L'\0');
    if (!GetDefaultPrinterW(buffer.data(), &size)) return {};
    return QString::fromWCharArray(buffer.c_str());
}

std::vector<PrinterTray> traysOf(const wchar_t* name)
{
    const int count = DeviceCapabilitiesW(name, nullptr, DC_BINS, nullptr, nullptr);
    if (count <= 0) return {};
    std::vector<WORD> ids(static_cast<std::size_t>(count));
    if (DeviceCapabilitiesW(name, nullptr, DC_BINS, reinterpret_cast<LPWSTR>(ids.data()), nullptr) != count) return {};
    std::vector<wchar_t> names(static_cast<std::size_t>(count) * kBinNameLength, L'\0');
    const bool named = DeviceCapabilitiesW(name, nullptr, DC_BINNAMES, names.data(), nullptr) == count;
    std::vector<PrinterTray> out;
    for (int i = 0; i < count; ++i) {
        PrinterTray tray;
        tray.id = ids[static_cast<std::size_t>(i)];
        if (named) {
            const wchar_t* field = names.data() + static_cast<std::size_t>(i) * kBinNameLength;
            tray.name = QString::fromWCharArray(field, static_cast<qsizetype>(wcsnlen(field, kBinNameLength)));
        }
        out.push_back(std::move(tray));
    }
    return out;
}

// The default paper and its margins, through an information context, which begins no job.
void readPaper(const wchar_t* name, PrinterInfo& info)
{
    HDC dc = CreateICW(L"WINSPOOL", name, nullptr, nullptr);
    if (dc == nullptr) return;
    const int dpiX = GetDeviceCaps(dc, LOGPIXELSX);
    const int dpiY = GetDeviceCaps(dc, LOGPIXELSY);
    if (dpiX > 0 && dpiY > 0) {
        const double kx = 72.0 / dpiX, ky = 72.0 / dpiY;
        // ONE resolution for the job, as `QPrinter::resolution()` has one: the vertical one, as Qt's Windows engine reads.
        info.dpi = dpiY;
        info.paperWidth = GetDeviceCaps(dc, PHYSICALWIDTH) * kx;
        info.paperHeight = GetDeviceCaps(dc, PHYSICALHEIGHT) * ky;
        info.printableX = GetDeviceCaps(dc, PHYSICALOFFSETX) * kx;
        info.printableY = GetDeviceCaps(dc, PHYSICALOFFSETY) * ky;
        info.printableWidth = GetDeviceCaps(dc, HORZRES) * kx;
        info.printableHeight = GetDeviceCaps(dc, VERTRES) * ky;
    }
    DeleteDC(dc);
}

} // namespace

Result<std::vector<PrinterInfo>> WinPrinting::printers() const
{
    constexpr DWORD kWhich = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
    DWORD needed = 0, returned = 0;
    EnumPrintersW(kWhich, nullptr, 4, nullptr, 0, &needed, &returned);
    std::vector<BYTE> buffer(needed);
    if (needed > 0 && !EnumPrintersW(kWhich, nullptr, 4, buffer.data(), needed, &needed, &returned)) {
        const DWORD code = GetLastError();
        RAWPAGE_LOG_WARNING(LogSubsystem::Ui) << "printing: EnumPrintersW failed --" << QString::number(code);
        return core::Error{core::ErrorCode::IoFailure, QLatin1String("error.print.printersUnavailable"), QString::number(code)};
    }
    const QString fallback = defaultPrinterName();
    const auto* listed = reinterpret_cast<const PRINTER_INFO_4W*>(buffer.data());
    std::vector<PrinterInfo> out;
    for (DWORD i = 0; i < returned; ++i) {
        const wchar_t* name = listed[i].pPrinterName;
        if (name == nullptr) continue;
        PrinterInfo info;
        info.name = QString::fromWCharArray(name);
        info.isDefault = !fallback.isEmpty() && info.name == fallback;
        info.supportsDuplex = DeviceCapabilitiesW(name, nullptr, DC_DUPLEX, nullptr, nullptr) == 1;
        info.supportsColor = DeviceCapabilitiesW(name, nullptr, DC_COLORDEVICE, nullptr, nullptr) == 1;
        info.trays = traysOf(name);
        readPaper(name, info);
        out.push_back(std::move(info));
    }
    RAWPAGE_LOG_INFO(LogSubsystem::Ui) << "printing:" << static_cast<int>(out.size()) << "printer(s) listed, the default"
                                       << (fallback.isEmpty() ? QStringLiteral("none") : fallback);
    return out;
}

} // namespace rawpage::platform::win
