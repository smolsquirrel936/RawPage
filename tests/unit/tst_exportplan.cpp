// tst_exportplan -- Stage 8 T12 (`Stage8-SaveExport-Plan.md` §6, D8-22, D8-25): which pages a picture export draws, into
// which files, under which names, and what a document's permissions refuse. Guide cases A-71's, A-73's and A-74's
// headless halves (`Stage8-SaveExport-Testing-Guide.md` §5.14).
//
// WHAT IT DOES NOT COVER (convention 19): the pages being DRAWN -- the plan names pages, and that each file holds the page
// it names is `tests/render/tst_exportengine.cpp`'s, by each page's identity text -- and the dialog that fills the request.

#include <catch2/catch_test_macros.hpp>

#include "core/doc/Permissions.h"
#include "core/export/ExportPlan.h"

#include <QSet>
#include <QStringList>

using namespace rawpage;
using namespace rawpage::core;

namespace {

PictureRequest request(std::vector<int> pages, QString pattern = QStringLiteral("{name}-{page}"))
{
    PictureRequest out;
    out.pages = std::move(pages);
    out.pattern = std::move(pattern);
    out.stem = QStringLiteral("report");
    out.folder = QStringLiteral("C:/out");
    return out;
}

std::vector<QString> blank(int count) { return std::vector<QString>(static_cast<std::size_t>(count)); }

QStringList names(const std::vector<PlannedPicture>& files)
{
    QStringList out;
    for (const PlannedPicture& file : files) out << file.name;
    return out;
}

} // namespace

TEST_CASE("exportplan names each page by the pattern, its number padded to the page count", "[exportplan][A-71]")
{
    auto planned = exporting::plan(request({0, 8, 99, 4}), blank(120));
    REQUIRE(planned);
    CHECK(names(planned.value()) == QStringList{"report-001.png", "report-009.png", "report-100.png", "report-005.png"});
    // In the order asked, a page asked twice drawn once.
    auto twice = exporting::plan(request({2, 2, 1}), blank(3));
    REQUIRE(twice);
    CHECK(names(twice.value()) == QStringList{"report-3.png", "report-2.png"});
    // Each format's suffix.
    PictureRequest jpeg = request({0});
    jpeg.encoding.format = ImageFormat::Jpeg;
    CHECK(names(exporting::plan(jpeg, blank(1)).value()) == QStringList{"report-1.jpg"});
    jpeg.encoding.format = ImageFormat::Bmp;
    CHECK(names(exporting::plan(jpeg, blank(1)).value()) == QStringList{"report-1.bmp"});
    jpeg.encoding.format = ImageFormat::Tiff;
    CHECK(names(exporting::plan(jpeg, blank(1)).value()) == QStringList{"report-1.tif"});
}

TEST_CASE("exportplan a label holding a slash and a colon makes a legal name, and different labels stay different",
          "[exportplan][A-73]")
{
    std::vector<QString> labels{QStringLiteral("A/1"), QStringLiteral("A:1"), QStringLiteral("CON"), QString(), QStringLiteral("a1 ")};
    auto planned = exporting::plan(request({0, 2, 3}, QStringLiteral("{label}")), labels);
    REQUIRE(planned);
    // A device name is a device whatever its suffix: prefixed. A page with no label is named by its number.
    CHECK(names(planned.value()) == QStringList{"A_1.png", "_CON.png", "4.png"});
    for (const QString& name : names(planned.value())) {
        CHECK_FALSE(name.contains(QLatin1Char('/')));
        CHECK_FALSE(name.contains(QLatin1Char(':')));
        CHECK_FALSE(name.contains(QLatin1Char('\\')));
    }
}

TEST_CASE("exportplan a pattern that collides with itself is refused before anything is written, naming both pages",
          "[exportplan][A-73]")
{
    // No page field: every page one name.
    auto none = exporting::plan(request({0, 1, 2}, QStringLiteral("{name}")), blank(3));
    REQUIRE_FALSE(none);
    CHECK(QLatin1String(none.error().messageKey) == QLatin1String("error.export.namesCollide"));
    CHECK(none.error().context.startsWith(QLatin1String("1 2 ")));
    // Two labels a slash and a colon apart become one name.
    std::vector<QString> labels{QStringLiteral("A/1"), QStringLiteral("A:1")};
    auto slashed = exporting::plan(request({0, 1}, QStringLiteral("{label}")), labels);
    REQUIRE_FALSE(slashed);
    CHECK(QLatin1String(slashed.error().messageKey) == QLatin1String("error.export.namesCollide"));
    // Two labels a case apart are one name to Windows.
    std::vector<QString> cased{QStringLiteral("ix"), QStringLiteral("IX")};
    auto folded = exporting::plan(request({0, 1}, QStringLiteral("{label}")), cased);
    REQUIRE_FALSE(folded);
    CHECK(folded.error().context.startsWith(QLatin1String("1 2 ")));
    // The control: the same labels with the page number beside them do not collide.
    CHECK(exporting::plan(request({0, 1}, QStringLiteral("{label}-{page}")), cased));
    // And a multi-page TIFF has one name, whatever its pattern.
    PictureRequest tiff = request({0, 1, 2}, QStringLiteral("{name}"));
    tiff.encoding.format = ImageFormat::Tiff;
    tiff.multiPage = true;
    auto one = exporting::plan(tiff, blank(3));
    REQUIRE(one);
    REQUIRE(one.value().size() == 1);
    CHECK(one.value()[0].name == QLatin1String("report.tif"));
    CHECK(one.value()[0].pages == std::vector<int>{0, 1, 2});
}

TEST_CASE("exportplan refuses what cannot be drawn: no page, a page outside, a resolution outside, a region of two pages",
          "[exportplan][A-71]")
{
    const auto key = [](const Result<std::vector<PlannedPicture>>& planned) { return QString(planned.error().messageKey); };
    CHECK(key(exporting::plan(request({}), blank(3))) == QLatin1String("error.export.noPages"));
    CHECK(key(exporting::plan(request({3}), blank(3))) == QLatin1String("error.export.noPages"));
    PictureRequest dpi = request({0});
    dpi.encoding.dpi = 71;
    CHECK(key(exporting::plan(dpi, blank(1))) == QLatin1String("error.export.badDpi"));
    dpi.encoding.dpi = 601;
    CHECK(key(exporting::plan(dpi, blank(1))) == QLatin1String("error.export.badDpi"));
    dpi.encoding.dpi = 600;
    CHECK(exporting::plan(dpi, blank(1)));
    PictureRequest png = request({0, 1});
    png.multiPage = true;
    CHECK(key(exporting::plan(png, blank(2))) == QLatin1String("error.export.multiPageTiffOnly"));
    PictureRequest region = request({0, 1});
    region.region = ShownRect{10, 10, 100, 50};
    CHECK(key(exporting::plan(region, blank(2))) == QLatin1String("error.export.regionOnePage"));
    region.pages.assign(1, 1);   // not `= {1}`: a one-element list trips -O2 -fsanitize's bounds warning (Stage 6 guide I-11)
    auto one = exporting::plan(region, blank(2));
    REQUIRE(one);
    CHECK(names(one.value()) == QStringList{"report-2.png"});
    region.region = ShownRect{10, 10, 0, 50};
    CHECK(key(exporting::plan(region, blank(2))) == QLatin1String("error.export.emptyRegion"));
    CHECK(key(exporting::plan(request({0}, QStringLiteral("  ")), blank(1))) == QLatin1String("error.export.emptyPattern"));
}

TEST_CASE("exportplan existing names only the planned files the folder holds", "[exportplan][A-73]")
{
    auto planned = exporting::plan(request({0, 1, 2}), blank(3));
    REQUIRE(planned);
    const QSet<QString> there{QStringLiteral("report-2.png"), QStringLiteral("unrelated.png")};
    CHECK(exporting::existing(planned.value(), [&there](const QString& name) { return there.contains(name); })
          == std::vector<QString>{QStringLiteral("report-2.png")});
    CHECK(exporting::existing(planned.value(), {}).empty());
}

TEST_CASE("exportplan a document's print and copy bits read as the engine answers them", "[exportplan][permissions][A-74]")
{
    // Not encrypted, or opened with the owner password: everything.
    CHECK(DocumentRights::fromBits(0xFFFFFFFFul) == DocumentRights{});
    // corpus/encrypted/owner-empty-user.pdf's /P -3904: printing, copying and the rest denied.
    const DocumentRights denied = DocumentRights::fromBits(static_cast<unsigned long>(static_cast<std::uint32_t>(-3904)));
    CHECK_FALSE(denied.print);
    CHECK_FALSE(denied.printHighQuality);
    CHECK_FALSE(denied.copy);
    // corpus/encrypted/no-copy.pdf's /P -2068: printing at low quality only, copying denied.
    const DocumentRights lowNoCopy = DocumentRights::fromBits(static_cast<unsigned long>(static_cast<std::uint32_t>(-2068)));
    CHECK(lowNoCopy.print);
    CHECK_FALSE(lowNoCopy.printHighQuality);
    CHECK_FALSE(lowNoCopy.copy);
    // The default -4: everything.
    CHECK(DocumentRights::fromBits(static_cast<unsigned long>(static_cast<std::uint32_t>(-4))) == DocumentRights{});

    Permissions permissions = Permissions::readOnly("error.edit.encrypted");
    CHECK(permissions.mayExport());
    CHECK(permissions.mayPrint());
    CHECK(permissions.printDpiCap() == kMaxExportDpi);
    permissions.setRights(lowNoCopy);
    const Status refused = permissions.mayExport();
    REQUIRE_FALSE(refused);
    CHECK(QLatin1String(refused.error().messageKey) == QLatin1String("error.export.copyForbidden"));
    CHECK(permissions.mayPrint());
    CHECK(permissions.printDpiCap() == kLowQualityDpi);
    permissions.setRights(denied);
    CHECK(QLatin1String(permissions.mayPrint().error().messageKey) == QLatin1String("error.print.forbidden"));
    // The rights are not the edits': a document refused every edit keeps what it permits a reader.
    CHECK(QLatin1String(permissions.refusalKey()) == QLatin1String("error.edit.encrypted"));
}
