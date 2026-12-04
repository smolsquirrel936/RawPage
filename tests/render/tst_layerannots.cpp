// tst_layerannots -- an ANNOTATION ON A LAYER, through the shipped backend. Stage 8 guide I-01, case A-111
// (`Stage8-SaveExport-Testing-Guide.md` §5); decisions D7-9 and D7-47 (`Stage7-Assembly-Plan.md` §3).
//
// THE ORACLE is the page content beside it (`LayeredPdf.h`): PDFium judges marked content's layer itself, so an annotation
// on the same membership is right exactly when it is drawn as its twin is -- under the file's own view and under every view
// a person can set, on screen and under the print flag. Nothing of ours decides what should be on the page.
//
// WHAT IT DOES NOT COVER (convention 19): the three places where the two rules differ by intent, which no row here reaches --
// a membership with no groups (ISO 32000-1 has it say nothing, PDFium hides content on it), a group whose `/ViewState` no
// `/AS` applies (D7-47(b)), and a field in print, below. Nor that a person's click reaches it: `tst_layerannotproduct`'s.

#include <catch2/catch_test_macros.hpp>

#include "LayeredPdf.h"
#include "TextOracle.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/cmd/commands/StructureCommands.h"
#include "core/doc/Document.h"
#include "core/doc/LayerTree.h"
#include "core/doc/SaveCoordinator.h"
#include "core/render/RenderRequest.h"
#include "pdf/DocumentBackendImpl.h"
#include "platform/win/WinDurableFiles.h"

#include <QFile>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::LayerId;
using core::render::RenderFlags;
namespace lp = layered_pdf;

namespace {

struct Live {
    QTemporaryDir scratch;
    pdf::DocumentBackendImpl backend;
    platform::win::WinDurableFiles durableFiles;
    QString path;
    core::DocumentHandle handle;
    std::unique_ptr<core::CommandJournal> journal;
    std::unique_ptr<core::SaveCoordinator> coordinator;
};

void open(Live& live)
{
    auto handle = live.backend.open(live.path, nullptr);
    REQUIRE(handle);
    live.handle = handle.value();
    core::Document document;
    REQUIRE(document.hydrate(live.backend, live.handle));
    live.journal = std::make_unique<core::CommandJournal>(std::move(document), live.backend.mutationSink(live.handle));
    Live* self = &live;
    live.journal->setShowHandler([self](const core::Scope&) { return self->backend.showEdits(self->handle, {}); },
                                 [self] { return self->backend.settleEdits(self->handle); });
    live.coordinator = std::make_unique<core::SaveCoordinator>(live.backend, &live.durableFiles);
}

std::unique_ptr<Live> openLive(const QByteArray& bytes = lp::build())
{
    auto live = std::make_unique<Live>();
    REQUIRE(live->scratch.isValid());
    live->path = live->scratch.filePath(QStringLiteral("layered.pdf"));
    QFile file(live->path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(bytes) == bytes.size());
    file.close();
    open(*live);
    return live;
}

QByteArray fileBytes(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

core::RasterImage raster(core::IDocumentBackend& backend, core::DocumentHandle handle, int index, RenderFlags flags)
{
    const core::Page* page = backend.pages(handle)->at(index);
    REQUIRE(page != nullptr);
    core::render::RenderRequest request;
    request.document = handle;
    request.pageIndex = index;
    request.deviceScale = 1.0;
    request.revision = core::Revision::initial();
    request.flags = flags;
    request.tile = core::render::TileRect{0, 0, static_cast<int>(std::ceil(page->displaySize().width)),
                                          static_cast<int>(std::ceil(page->displaySize().height))};
    auto image = backend.rasterizer(handle)->raster(request);
    if (!image) UNSCOPED_INFO(image.error().messageKey.data() << " " << image.error().context.toStdString());
    REQUIRE(image);
    return std::move(image).value();
}

bool inked(const core::RasterImage& image, double left, int row)
{
    const int x = static_cast<int>(left + lp::kBoxWidth / 2);
    const int y = static_cast<int>(lp::kPageHeight - lp::rowBottom(row) - lp::kBoxHeight / 2);
    const auto* px = reinterpret_cast<const unsigned char*>(image.pixels.constData()) + static_cast<std::ptrdiff_t>(y) * image.bytesPerLine + x * 4;
    return px[0] < 200 || px[1] < 200 || px[2] < 200;
}

constexpr RenderFlags kScreen = RenderFlags::Annotations;
const RenderFlags kPrint = RenderFlags::Annotations | RenderFlags::Printing;

struct Seen {
    std::set<std::string> content;
    std::set<std::string> annotations;
};
Seen seen(core::IDocumentBackend& backend, core::DocumentHandle handle, int page, RenderFlags flags)
{
    const core::RasterImage image = raster(backend, handle, page, flags);
    Seen out;
    for (std::size_t at = 0; at < lp::rows().size(); ++at) {
        const int row = static_cast<int>(at);
        if (inked(image, lp::kContentLeft, row)) out.content.insert(lp::rows()[at].name);
        if (inked(image, lp::kAnnotLeft, row)) out.annotations.insert(lp::rows()[at].name);
    }
    return out;
}

// The contents -- the row's name -- of each annotation of page `page` the backend says the view hides, through the MODEL'S
// listing: the identity a window treats as hidden.
std::set<std::string> offScreen(Live& live, int page)
{
    std::set<std::string> out;
    const core::AnnotationStore& store = live.journal->document().annotations();
    for (const core::AnnotationPlacement& at : live.backend.annotationsOffScreen(live.handle)) {
        if (at.page != page) continue;
        REQUIRE(at.position < static_cast<int>(store.listing(page).size()));
        const auto& entry = store.listing(page)[static_cast<std::size_t>(at.position)];
        REQUIRE(entry.annotation);
        out.insert(store.at(*entry.annotation).contents.toStdString());
    }
    return out;
}

std::set<std::string> every()
{
    std::set<std::string> out;
    for (const lp::Row& row : lp::rows()) out.insert(row.name);
    return out;
}

std::set<std::string> fields()
{
    std::set<std::string> out;
    for (const lp::Row& row : lp::rows())
        if (row.widget) out.insert(row.name);
    return out;
}

std::set<std::string> without(std::set<std::string> from, const std::set<std::string>& gone)
{
    for (const std::string& name : gone) from.erase(name);
    return from;
}

// Every page, on screen and in print: each annotation drawn exactly as its twin, and what the backend says is off screen is
// what is not drawn there.
void checkTwins(Live& live)
{
    for (int page = 0; page < 3; ++page) {
        INFO("page " << page);
        const Seen screen = seen(live.backend, live.handle, page, kScreen);
        CHECK(screen.annotations == screen.content);
        CHECK(offScreen(live, page) == without(every(), screen.annotations));
        const Seen print = seen(live.backend, live.handle, page, kPrint);
        CHECK(print.annotations == print.content);
    }
}

std::vector<LayerId> ids(const std::vector<long long>& numbers)
{
    std::vector<LayerId> out;
    for (const long long number : numbers) out.push_back(LayerId::ofObject(number));
    return out;
}

} // namespace

TEST_CASE("render.layers.annotations: the file's own view draws each annotation as the content beside it", "[layers][S8-I-01][A-111]")
{
    auto live = openLive();
    // The oracle answers both ways, on screen and in print, and not the same way -- or the comparison says nothing.
    const Seen screen = seen(live->backend, live->handle, 0, kScreen);
    const Seen print = seen(live->backend, live->handle, 0, kPrint);
    CHECK(screen.content.count("on") == 1);
    CHECK(screen.content.count("off") == 0);
    CHECK(screen.content.count("print only") == 0);
    CHECK(screen.content.count("screen only") == 1);
    CHECK(print.content.count("print only") == 1);
    CHECK(print.content.count("screen only") == 0);
    checkTwins(*live);
    // No edit: nothing dirtied, and what Save would write is the file's own bytes.
    CHECK_FALSE(live->journal->isDirty());
    const QString revision = live->scratch.filePath(QStringLiteral("revision.pdf"));
    REQUIRE(live->backend.writeRevision(live->handle, revision, core::SaveForm::Append));
    CHECK(fileBytes(revision).toHex() == fileBytes(live->path).toHex());
}

TEST_CASE("render.layers.annotations: every view draws each annotation as the content beside it", "[layers][S8-I-01][A-111]")
{
    auto live = openLive();
    const std::vector<long long> groups = {lp::kOn, lp::kOff, lp::kPrintOnly, lp::kScreenOnly};
    std::set<std::set<std::string>> pictures;
    for (unsigned hidden = 0; hidden < 16; ++hidden) {
        std::vector<long long> off;
        for (std::size_t at = 0; at < groups.size(); ++at)
            if ((hidden >> at) & 1u) off.push_back(groups[at]);
        INFO("hidden " << hidden);
        REQUIRE(live->backend.showLayers(live->handle, ids(off)));
        checkTwins(*live);
        pictures.insert(seen(live->backend, live->handle, 0, kScreen).annotations);
    }
    CHECK(pictures.size() > 8);   // the views were different views
    CHECK_FALSE(live->journal->isDirty());
}

TEST_CASE("render.layers.annotations: a duplicated page's annotations are on the layers of what they copy", "[layers][S8-I-01][A-111]")
{
    auto live = openLive();
    core::CommandJournal& journal = *live->journal;
    const std::set<std::string> hiddenAtOpen = offScreen(*live, 0);
    REQUIRE(hiddenAtOpen.count("off") == 1);

    // A DUPLICATE'S copies have numbers and names of their own; they are on the layers of what they copy.
    REQUIRE(journal.run(std::make_unique<core::DuplicatePagesCommand>(std::vector<int>{0})));
    REQUIRE(live->backend.pages(live->handle)->count() == 4);
    for (int page = 0; page < 4; ++page) {
        INFO("page " << page);
        const Seen now = seen(live->backend, live->handle, page, kScreen);
        // A duplicate brings no field (D7-2): its copies are the other rows'.
        const std::set<std::string> none = page == 1 ? fields() : std::set<std::string>{};
        CHECK(now.annotations == without(now.content, none));
        CHECK(offScreen(*live, page) == without(hiddenAtOpen, none));
    }
    REQUIRE(journal.undo());
    checkTwins(*live);

}

TEST_CASE("render.layers.annotations: layer commands and a save keep each annotation with its layer", "[layers][S8-I-01][A-111]")
{
    // However the second page holds its annotations: a merge of a layer a DIRECT one is on was refused until guide I-02.
    for (const lp::Second second : {lp::Second::Referenced, lp::Second::Direct, lp::Second::OwnArray, lp::Second::SharedArray}) {
        INFO("the second page's annotations: " << static_cast<int>(second));
        auto live = openLive(lp::build(second));
        core::CommandJournal& journal = *live->journal;

        // MERGED: what was on the hidden group is on the other, and goes with it. Deleted: a group no list names hides nothing.
        REQUIRE(journal.run(std::make_unique<core::MergeLayersCommand>(ids({lp::kOff}), LayerId::ofObject(lp::kOn))));
        REQUIRE(journal.settle());
        CHECK(seen(live->backend, live->handle, 1, kScreen).annotations.count("off") == 1);
        checkTwins(*live);
        REQUIRE(live->backend.showLayers(live->handle, ids({lp::kOn})));
        CHECK(seen(live->backend, live->handle, 1, kScreen).annotations.count("off") == 0);
        checkTwins(*live);
        REQUIRE(journal.undo());
        REQUIRE(journal.run(std::make_unique<core::DeleteLayerCommand>(ids({lp::kOff}))));
        CHECK(seen(live->backend, live->handle, 1, kScreen).annotations.count("off") == 1);
        checkTwins(*live);

        // SAVED, opened fresh: the annotations' own flags as they were -- the view is in no byte -- and drawn as they are here.
        REQUIRE(live->coordinator->save(journal, live->path));
        checkTwins(*live);
        auto fresh = openLive(fileBytes(live->path));
        for (const core::Annotation& a : fresh->journal->document().annotations().all()) CHECK(a.flags == core::AnnotationFlag::Print);
        checkTwins(*fresh);
    }
}

TEST_CASE("render.layers.annotations: a duplicated and a turned page go with the layer a merge put them on", "[layers][S8-I-02][S8-I-03][A-114]")
{
    for (const bool mergeFirst : {true, false}) {
        INFO((mergeFirst ? "merged first" : "merged last"));
        auto live = openLive();
        core::CommandJournal& journal = *live->journal;
        const auto merge = [&] {
            REQUIRE(journal.run(std::make_unique<core::MergeLayersCommand>(ids({lp::kOff}), LayerId::ofObject(lp::kOn))));
        };
        if (mergeFirst) merge();
        REQUIRE(journal.run(std::make_unique<core::DuplicatePagesCommand>(std::vector<int>{1})));
        REQUIRE(journal.run(std::make_unique<core::RotatePageCommand>(0, 180)));
        if (!mergeFirst) merge();
        REQUIRE(journal.settle());
        // The copy is page 3, and draws what its source draws, content and comments both, whichever layer is hidden.
        for (const bool hidden : {false, true}) {
            INFO((hidden ? "the survivor hidden" : "the survivor shown"));
            REQUIRE(live->backend.showLayers(live->handle, hidden ? ids({lp::kOn}) : ids({})));
            const Seen source = seen(live->backend, live->handle, 1, kScreen);
            const Seen copy = seen(live->backend, live->handle, 2, kScreen);
            CHECK(source.content.count("off") == (hidden ? 0 : 1));
            CHECK(source.annotations.count("off") == (hidden ? 0 : 1));
            CHECK(copy.content == source.content);
            CHECK(copy.annotations == without(source.annotations, fields()));   // a duplicate brings no field (D7-2)
        }
        REQUIRE(live->coordinator->save(journal, live->path));
        auto fresh = openLive(fileBytes(live->path));
        CHECK(fresh->backend.pages(fresh->handle)->at(0)->rotation() == core::PageRotation::Half);
        REQUIRE(fresh->backend.showLayers(fresh->handle, ids({lp::kOn})));
        for (const int page : {1, 2, 3}) {
            INFO("page " << page);
            const Seen now = seen(fresh->backend, fresh->handle, page, kScreen);
            CHECK(now.content.count("off") == 0);
            CHECK(now.annotations.count("off") == 0);
        }
    }
}

TEST_CASE("render.layers.annotations: a merge undone after a save draws every layer as before it", "[layers][S8-I-04][A-118]")
{
    const std::vector<std::vector<long long>> views = {{}, {lp::kOn}, {lp::kOff}, {lp::kOn, lp::kOff}};
    // Every page under every view, content and comments: what the document looked like, whatever it was told to hide.
    const auto drawn = [&views](Live& live) {
        std::vector<Seen> out;
        for (const std::vector<long long>& hidden : views) {
            REQUIRE(live.backend.showLayers(live.handle, ids(hidden)));
            for (int page = 0; page < 3; ++page) out.push_back(seen(live.backend, live.handle, page, kScreen));
        }
        return out;
    };
    const auto same = [](const std::vector<Seen>& a, const std::vector<Seen>& b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Seen& x, const Seen& y) {
                   return x.content == y.content && x.annotations == y.annotations;
               });
    };
    for (const lp::Second second : {lp::Second::Referenced, lp::Second::Direct, lp::Second::OwnArray, lp::Second::SharedArray}) {
        for (const bool whole : {false, true}) {
            INFO("the second page's annotations: " << static_cast<int>(second) << (whole ? ", saved whole" : ", saved by an append"));
            auto live = openLive(lp::build(second));
            core::CommandJournal& journal = *live->journal;
            const std::vector<Seen> before = drawn(*live);
            CHECK(before[0].content.count("off") == 1);          // nothing hidden: drawn
            CHECK(before[2 * 3].content.count("off") == 0);      // its layer hidden: not

            REQUIRE(journal.run(std::make_unique<core::MergeLayersCommand>(ids({lp::kOff}), LayerId::ofObject(lp::kOn))));
            REQUIRE(journal.settle());
            const std::vector<Seen> merged = drawn(*live);
            CHECK_FALSE(same(merged, before));
            QString path = live->path;
            if (whole) {
                path = live->scratch.filePath(QStringLiteral("whole.pdf"));
                REQUIRE(live->coordinator->saveAs(journal, path));
            } else {
                REQUIRE(live->coordinator->save(journal, path));
            }
            CHECK(same(drawn(*live), merged));

            REQUIRE(journal.undo());
            REQUIRE(journal.settle());
            CHECK(same(drawn(*live), before));                   // on screen, before any save
            REQUIRE(live->coordinator->save(journal, path));
            CHECK(same(drawn(*live), before));
            auto fresh = openLive(fileBytes(path));
            CHECK(same(drawn(*fresh), before));                  // and in the file
            REQUIRE(journal.redo());
            REQUIRE(journal.settle());
            CHECK(same(drawn(*live), merged));
        }
    }
}

TEST_CASE("render.layers.annotations: a page inserted brings its comments' layers into a document with none", "[layers][S8-I-01][A-111]")
{
    auto source = openLive();
    auto target = std::make_unique<Live>();
    REQUIRE(target->scratch.isValid());
    target->path = target->scratch.filePath(QStringLiteral("target.pdf"));
    REQUIRE(QFile::copy(test_oracle::corpusPath("export/report.pdf"), target->path));
    QFile::setPermissions(target->path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    open(*target);
    CHECK(target->backend.annotationsOffScreen(target->handle).empty());
    auto copied = target->backend.copyPages(source->path, {0});
    REQUIRE(copied);
    REQUIRE(target->journal->run(std::make_unique<core::InsertPagesCommand>(1, copied.value())));
    const Seen screen = seen(target->backend, target->handle, 1, kScreen);
    CHECK(screen.content.count("off") == 0);
    // A page copied brings no field (D7-4).
    CHECK(screen.annotations == without(screen.content, fields()));
    CHECK(offScreen(*target, 1) == without(without(every(), fields()), screen.annotations));
}
