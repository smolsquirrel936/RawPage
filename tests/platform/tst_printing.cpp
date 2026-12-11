// tst_printing -- guide case A-81 (`Stage8-SaveExport-Testing-Guide.md` §5.15), Stage 8 T13, decision D8-24: `WinPrinting`
// against this machine.
//
// THE ORACLE IS QT'S OWN READING OF THE SAME PRINTERS (`QPrinterInfo`, `QPrinter`), code that shares nothing with
// `WinPrinting` but Windows: the names and the default, whether each says it can print two-sided and in colour, its
// resolution, and its default paper's printable area as `QPrinter`'s page layout states it.
//
// WHAT IT DOES NOT COVER (convention 19): a printer on paper -- this machine has none (P-3, 2026-12-12: Microsoft Print to
// PDF, XPS Document Writer, OneNote and Fax), so trays and duplex are read off drivers that have one tray and no duplex,
// and a real printer's are M-07's; that no job is sent is by construction (no `StartDoc` in `WinPrinting.cpp`), not
// observed; the tray NAMES have no second reader -- Qt exposes no tray name publicly -- so they are held to being named,
// numbered and distinct.

#include <catch2/catch_test_macros.hpp>

#include "platform/win/WinPrinting.h"

#include <QPageLayout>
#include <QPrinter>
#include <QPrinterInfo>

#include <algorithm>
#include <set>

using namespace rawpage;

TEST_CASE("printing: every installed printer as Windows lists it, with its default, duplex, colour, trays and margins",
          "[platform][printing][A-81]")
{
    const platform::win::WinPrinting printing;
    const core::Result<std::vector<platform::PrinterInfo>> listed = printing.printers();
    REQUIRE(listed);
    const std::vector<platform::PrinterInfo>& printers = listed.value();

    // THE NAMES: the same set as Qt's, each once.
    std::set<QString> ours;
    for (const platform::PrinterInfo& info : printers) CHECK(ours.insert(info.name).second);
    const QStringList qtNames = QPrinterInfo::availablePrinterNames();
    const std::set<QString> theirs(qtNames.begin(), qtNames.end());
    CHECK(ours == theirs);
    INFO(printers.size() << " printer(s)");

    // THE DEFAULT: one or none, and Qt's.
    const QString qtDefault = QPrinterInfo::defaultPrinterName();
    const auto defaults = std::count_if(printers.begin(), printers.end(), [](const platform::PrinterInfo& p) { return p.isDefault; });
    CHECK(defaults == (qtDefault.isEmpty() ? 0 : 1));
    for (const platform::PrinterInfo& info : printers) {
        INFO(info.name.toStdString());
        CHECK(info.isDefault == (info.name == qtDefault));
        const QPrinterInfo qt = QPrinterInfo::printerInfo(info.name);
        REQUIRE_FALSE(qt.isNull());
        // Two-sided: Qt lists a duplex mode beyond None only where the driver says it can.
        const QList<QPrinter::DuplexMode> duplex = qt.supportedDuplexModes();
        const bool qtDuplex = duplex.contains(QPrinter::DuplexLongSide) || duplex.contains(QPrinter::DuplexShortSide);
        CHECK(info.supportsDuplex == qtDuplex);
        CHECK(info.supportsColor == qt.supportedColorModes().contains(QPrinter::Color));
        // Trays: numbered as drivers number them, each named and distinct.
        std::set<int> ids;
        for (const platform::PrinterTray& tray : info.trays) {
            CHECK(tray.id > 0);
            CHECK_FALSE(tray.name.isEmpty());
            CHECK(ids.insert(tray.id).second);
        }
        if (info.dpi == 0) {
            // A driver with no information context leaves the geometry unsaid, and says so by zeros.
            CHECK(info.paperWidth == 0.0);
            continue;
        }
        // The resolution and the default paper's printable area, against Qt's page layout of the same printer.
        QPrinter printer(qt, QPrinter::HighResolution);
        CHECK(info.dpi == printer.resolution());
        const QPageLayout layout = printer.pageLayout();
        const QRectF paper = layout.fullRectPoints();
        const QRectF paint = layout.paintRectPoints();
        INFO("paper " << paper.width() << " x " << paper.height() << "; paint " << paint.x() << ", " << paint.y() << " "
                      << paint.width() << " x " << paint.height());
        INFO("ours " << info.paperWidth << " x " << info.paperHeight << "; printable " << info.printableX << ", " << info.printableY
                     << " " << info.printableWidth << " x " << info.printableHeight);
        // Qt rounds its page sizes to whole points: one point either way.
        CHECK(std::abs(info.paperWidth - paper.width()) <= 1.0);
        CHECK(std::abs(info.paperHeight - paper.height()) <= 1.0);
        // The printable area inside the paper, and Qt's minimum margins as its own.
        CHECK(info.printableX >= 0.0);
        CHECK(info.printableY >= 0.0);
        CHECK(info.printableX + info.printableWidth <= info.paperWidth + 0.01);
        CHECK(info.printableY + info.printableHeight <= info.paperHeight + 0.01);
        const QMarginsF minimum = layout.minimumMargins();
        CHECK(std::abs(info.printableX - minimum.left()) <= 1.0);
        CHECK(std::abs(info.printableY - minimum.top()) <= 1.0);
    }
}
