// platform/win/WinPrinting -- what a printer can do and what its paper is, asked of Windows and never printed to. Stage 8
// T13 (`Stage8-SaveExport-Plan.md` D8-24, Q5; guide A-81). The seventh of the eighteen interfaces built.
//
// WHAT IT ASKS, and of whom:
//   * the printers -- `EnumPrintersW` at level 4, local and connected, the list the Printers & scanners page shows;
//     `GetDefaultPrinterW` for the default. Level 4 asks no print server: level 2 would, once per network printer;
//   * duplex and colour -- `DeviceCapabilitiesW` (`DC_DUPLEX`, `DC_COLORDEVICE`): what the DRIVER says it can do, where
//     `QPrinterInfo` reports a list of modes Qt has mapped;
//   * the trays -- `DC_BINS` and `DC_BINNAMES`, each with the driver's number and its own name ("Tray 2", "Manual Feed");
//   * the resolution and the default paper's unprintable margins -- an INFORMATION context (`CreateICW`), which draws
//     nothing and begins no job: `LOGPIXELSX`/`Y`, `PHYSICALWIDTH`/`HEIGHT`, `PHYSICALOFFSETX`/`Y`, `HORZRES`/`VERTRES`,
//     in points. A driver that gives no context -- offline, or a fax or note-taking driver -- leaves those zero.
//
// IT MAKES NO POLICY: which printer, which tray, which resolution and what a margin means for a page are
// `core/print/PrintPlan`'s and the print dialog's. And it SENDS NOTHING: no `StartDoc` is in this file (`submit` was
// removed from the interface at T13). Nothing here writes a file, so no `layer-lint` waiver.
//
// WHAT THE TESTS CANNOT REACH (`tests/platform/tst_printing.cpp` says so at its case): a printer that is not installed on
// the machine that runs them -- on this one (2026-12-12) Microsoft Print to PDF, XPS Document Writer, OneNote and Fax,
// none of them a printer on paper (the plan's P-3); and a driver that answers slowly.

#ifndef RAWPAGE_PLATFORM_WIN_WINPRINTING_H
#define RAWPAGE_PLATFORM_WIN_WINPRINTING_H

#include "platform/platform.h"

namespace rawpage::platform::win {

class WinPrinting final : public IPrinting {
public:
    Result<std::vector<PrinterInfo>> printers() const override;
};

} // namespace rawpage::platform::win

#endif // RAWPAGE_PLATFORM_WIN_WINPRINTING_H
