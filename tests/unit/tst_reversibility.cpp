// tst_reversibility -- apply then revert is the identity, for every registered command over the corpus.
// Stage 3 T5, guide cases A-43 and A-44 (`Stage3-Mutation-Testing-Guide.md` §5.7).
//
// THE PROPERTY: for every `Commands.def` row × every editable corpus file × the first and last page ×
// each sample the row's generator makes, `apply()` then `revert()` restores `Document::modelHash()` AND
// leaves the real `pdf/ops/MutationSinkImpl` with an EMPTY delta -- nothing to write. The model and the
// sink are checked separately because a revert can restore one and forget the other, and each is a
// different user-visible bug: a model left rotated is a wrong screen, a sink left rotated is a file
// saved with a change the user undid.
//
// THE HARNESS IS A FUNCTION THAT RETURNS FAILURES rather than a block of CHECKs, so that A-44 can run
// the SAME harness over planted liars and assert it reports them. A harness that cannot read a wrong
// answer passes every command, and the control is what says this one can.
//
// It also requires `apply()` to CHANGE something (the hash or the delta). Without that, a command
// whose apply and revert both do nothing passes the property trivially (convention 22).
//
// The tag `[revert:Class]` is what `tools/mutation-lint` (T6) looks for, per command class (D3-12).
//
// WHAT IT DOES NOT COVER (convention 19):
//   * the ENGINE. The backend is `tests/unit/CosBackend.h`, whose page tree comes from the first-party
//     walk; the files whose readers disagree are refused by the shipped backend, and the one measured
//     disagreement, `malformed/pages-loop.pdf` (guide issue I-07), is excluded here by name for that
//     reason -- the product never lets it be edited.
//   * the journal. Commands are applied to a `Document` directly; `tst_journal` covers running them.
//   * SAVE. An empty delta says there is nothing to write; that a written rotation reads back is T8's.

#include <catch2/catch_test_macros.hpp>

#include "CosBackend.h"
#include "SaveSession.h"
#include "core/cmd/CommandRegistry.h"
#include "core/cmd/commands/AnnotationCommands.h"
#include "core/cmd/commands/AttachmentCommands.h"
#include "core/cmd/commands/BookmarkCommands.h"
#include "core/cmd/commands/DecorationCommands.h"
#include "core/cmd/commands/DestinationCommands.h"
#include "core/cmd/commands/FlattenCommands.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/Flatten.h"
#include "core/cmd/commands/MetadataCommands.h"
#include "core/cmd/commands/StructureCommands.h"
#include "core/cmd/commands/PageCommands.h"
#include "core/doc/Document.h"
#include "core/doc/DrawnShapes.h"
#include "core/doc/Stamps.h"
#include "core/doc/TypedText.h"
#include "pdf/ops/ObjectGraphCopier.h"
#include "pdf/ops/AppearanceStreamBuilder.h"
#include "pdf/ops/PageStamp.h"

#include <QFile>
#include <QJsonDocument>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>

using namespace rawpage;
using core::Command;
using core::RotatePageCommand;

namespace {

namespace fs = std::filesystem;

// The instant every in-place command of the sweep stamps (2026-10-10T00:00:00Z).
constexpr std::int64_t kEditInstant = 1791590400;

// Stage 7 T13: refs-every-kind.pdf's page 3 as a stamp's page, read once for the whole sweep -- nothing when it cannot be.
const std::optional<core::StampPage>& pageThree()
{
    static const std::optional<core::StampPage> page = []() -> std::optional<core::StampPage> {
        QFile file(QString::fromStdString(std::string(RAWPAGE_CORPUS_DIR) + "/assembly/refs-every-kind.pdf"));
        if (!file.open(QIODevice::ReadOnly)) return std::nullopt;
        const QByteArray bytes = file.readAll();
        auto copied = pdf::ops::ObjectGraphCopier::copyFile(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())), {2});
        if (!copied) return std::nullopt;
        auto made = pdf::ops::PageStamp::fromPayload(copied.value().graph);
        return made ? std::optional<core::StampPage>(made.value()) : std::nullopt;
    }();
    return page;
}

// What page `page` owns, in its listing order.
std::vector<core::AnnotationId> ownedIds(const core::Document& document, int page)
{
    std::vector<core::AnnotationId> ids;
    const core::AnnotationStore& store = document.annotations();
    if (!store.status()) return ids;
    for (const std::size_t index : store.onPage(page)) ids.push_back(store.at(index).id);
    return ids;
}

// Stage 6 T9: what page `page` owns that a reply or a status may answer -- not a pop-up, not a state reply, not a
// `ReadOnly` one (D6-27), not a direct dictionary (D6-36) -- as the store holds them.
std::vector<core::Annotation> answerable(const core::Document& document, int page)
{
    std::vector<core::Annotation> out;
    const core::AnnotationStore& store = document.annotations();
    if (!store.status()) return out;
    for (const std::size_t index : store.onPage(page)) {
        const core::Annotation& a = store.at(index);
        if (a.subtype == core::AnnotationSubtype::Popup || a.isStateReply() || a.hasFlag(core::AnnotationFlag::ReadOnly)) continue;
        if (a.id.kind == core::AnnotationId::Kind::Direct) continue;   // no object for /IRT to name (D6-36)
        out.push_back(a);
    }
    return out;
}

// Stage 7 T5: the pages an insert and a replace carry -- copied ONCE, here, from two corpus files: a page whose
// annotations come with it (a note, its pop-up, a reply, a link) and a page that inherits all four inheritable keys.
// One payload of one page each, so a replace of any one page has a payload of its size.
const core::CopiedPages& payloadOf(const char* relative, int page)
{
    static std::map<std::string, core::CopiedPages> made;
    const std::string key = std::string(relative) + "#" + std::to_string(page);
    if (const auto found = made.find(key); found != made.end()) return found->second;
    QFile file(QString::fromStdString(std::string(RAWPAGE_CORPUS_DIR) + "/" + relative));
    REQUIRE(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    auto copied = pdf::ops::ObjectGraphCopier::copyFile(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())),
                                                        {page});
    REQUIRE(copied);
    return made.emplace(key, std::move(copied).value()).first->second;
}

// Makes the commands to try on page `page` of `document`.
using Generator = std::function<std::vector<std::unique_ptr<Command>>(const core::Document& document, int page)>;

// Stage 7 T14: a header on ONE page -- its range that page -- in all six areas, every field.
core::HeaderFooterSpec reversibilityHeader(int page)
{
    core::HeaderFooterSpec spec;
    spec.areas = {QStringLiteral("<<file>>"), QStringLiteral("<<date>> <<time>>"), QStringLiteral("<<label>>"),
                  QStringLiteral("Page <<page>> of <<count>>"), QStringLiteral("<<path>>"), QStringLiteral("RawPage")};
    spec.size = 6;
    spec.top = 2;
    spec.bottom = 2;
    spec.left = 2;
    spec.right = 2;
    spec.range = QString::number(page + 1);
    return spec;
}

core::HeaderFooterSpec reversibilityBates(int page)
{
    core::HeaderFooterSpec spec = reversibilityHeader(page);
    spec.areas = {};
    spec.areas[5] = QStringLiteral("<<bates>>");
    spec.bates = core::BatesFormat{QStringLiteral("R"), QString(), 6, 1};
    return spec;
}

// Stage 7 T17: the groups a person sees and a command may change, in `/OCGs` order -- none where the tree is read-only.
std::vector<core::LayerId> editableLayers(const core::Document& document)
{
    std::vector<core::LayerId> out;
    if (!document.layers().status()) return out;
    for (const core::Layer& layer : document.layers().layers()) {
        if (!layer.decoration) out.push_back(layer.id);
    }
    return out;
}

// Stage 7 T18: the elements a command may change, in logical order -- none where the tree is read-only.
std::vector<core::TagElementId> editableTags(const core::Document& document)
{
    std::vector<core::TagElementId> out;
    if (!document.tags().status()) return out;
    for (const core::TagRow& row : document.tags().preorder()) {
        const core::TagElement* element = document.tags().find(row.id);
        if (element != nullptr && element->isEditable()) out.push_back(row.id);
    }
    return out;
}

// Stage 7 T15: watermarks on ONE page -- a print-only text one behind, and a tiled image one in front.
core::WatermarkSpec reversibilityText(int page)
{
    core::WatermarkSpec spec;
    spec.text = QStringLiteral("REVERSIBLE");
    spec.size = 24;
    spec.usage = core::WatermarkUsage::PrintOnly;
    spec.range = QString::number(page + 1);
    return spec;
}

core::WatermarkSpec reversibilityImage(int page)
{
    core::WatermarkSpec spec;
    spec.source = core::WatermarkSource::Image;
    auto pixels = core::stampImageFromPixels(4, 4, QByteArray(48, '\x60'), QByteArray(16, '\x80'));
    if (pixels) spec.image = pixels.value();
    spec.behind = false;
    spec.tile = true;
    spec.scaleMode = core::WatermarkScale::Absolute;
    spec.scale = 10;
    spec.tileGap = 40;
    spec.range = QString::number(page + 1);
    return spec;
}

core::FieldValues reversibilityFields()
{
    return core::FieldValues{QDate(2026, 11, 23), QTime(12, 0), QStringLiteral("reversibility.pdf"), QStringLiteral("C:/r/reversibility.pdf")};
}

// A remove run behind applies -- one of its own kind, which it takes, and one of the other kind, which it must leave, so
// the sink has something to write -- applied in order and reverted in reverse: see the generators.
class AppliedThenRemoved final : public Command {
public:
    AppliedThenRemoved(std::unique_ptr<Command> taken, std::unique_ptr<Command> left, std::unique_ptr<Command> removed)
        : removed_(std::move(removed))
    {
        applied_.push_back(std::move(taken));
        applied_.push_back(std::move(left));
    }
    QLatin1String typeId() const override { return removed_->typeId(); }
    core::CatalogText name() const override { return removed_->name(); }
    core::Scope scope() const override { return removed_->scope(); }
    core::Operation operation() const override { return removed_->operation(); }
    bool apply(core::Document& document, core::MutationSink& sink) override
    {
        std::size_t done = 0;
        for (; done < applied_.size(); ++done) {
            if (!applied_[done]->apply(document, sink)) break;
        }
        if (done == applied_.size() && removed_->apply(document, sink)) return true;
        while (done > 0) (void)applied_[--done]->revert(document, sink);
        return false;
    }
    bool revert(core::Document& document, core::MutationSink& sink) override
    {
        if (!removed_->revert(document, sink)) return false;
        for (auto it = applied_.rbegin(); it != applied_.rend(); ++it) {
            if (!(*it)->revert(document, sink)) return false;
        }
        return true;
    }
    QJsonObject serialize() const override { return removed_->serialize(); }

private:
    std::vector<std::unique_ptr<Command>> applied_;
    std::unique_ptr<Command> removed_;
};
using Generators = std::map<std::string, Generator>;

// Stage 7 T11: whether the outline commands can run on `document` at all, and a bookmark RawPage made.
bool outlineEditable(const core::Document& document)
{
    return document.permissions().may(core::Operation::EditOutline) && document.outline().status();
}

core::OutlineItem reversibilityBookmark(int page, int ordinal)
{
    core::OutlineItem item;
    item.id = core::newBookmarkId(QString(32, QLatin1Char('7')), ordinal);
    item.title = QStringLiteral("Reversibility %1").arg(ordinal);
    core::Destination at;
    at.pageIndex = page;
    at.fit = core::Destination::Fit::Fit;
    item.action = core::OutlineAction::goTo(at);
    item.destination = at;
    return item;
}


// THE PRODUCTION GENERATORS: one per `Commands.def` row. A row with none fails A-43.
const Generators& registeredGenerators()
{
    static const Generators table{
        {"page.rotate",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             for (int degrees : {90, 180, 270})
                 out.push_back(std::make_unique<RotatePageCommand>(page, degrees));
             // Stage 7 T8: the page and the last as a SET, one command (guide A-59).
             const int last = document.pages().count() - 1;
             if (last > page) out.push_back(std::make_unique<RotatePageCommand>(std::vector<int>{page, last}, 90));
             return out;
         }},
        // Stage 7 T2: the page order -- the page moved to the other end, deleted, duplicated, and the first and
        // last pages as a SET, wherever the document has room; nothing where its tree is damaged or the page is
        // refused (D7-21), which the pre-flight would refuse before apply.
        {"page.move",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const int count = document.pages().count();
             if (count < 2 || !document.permissions().mayRestructurePages() || !document.permissions().mayEditPage(page))
                 return out;
             out.push_back(std::make_unique<core::MovePagesCommand>(std::vector<int>{page}, page == 0 ? count - 1 : 0));
             if (count >= 3 && page == 0) out.push_back(std::make_unique<core::MovePagesCommand>(std::vector<int>{0, count - 1}, 1));
             return out;
         }},
        {"page.delete",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const int count = document.pages().count();
             if (count < 2 || !document.permissions().mayRestructurePages() || !document.permissions().mayEditPage(page))
                 return out;
             out.push_back(std::make_unique<core::DeletePagesCommand>(std::vector<int>{page}));
             if (count >= 3 && page == 0) out.push_back(std::make_unique<core::DeletePagesCommand>(std::vector<int>{0, count - 1}));
             return out;
         }},
        {"page.duplicate",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const int count = document.pages().count();
             if (!document.permissions().mayRestructurePages() || !document.permissions().mayEditPage(page)) return out;
             out.push_back(std::make_unique<core::DuplicatePagesCommand>(std::vector<int>{page}));
             if (count >= 2 && page == 0) out.push_back(std::make_unique<core::DuplicatePagesCommand>(std::vector<int>{0, count - 1}));
             return out;
         }},
        // Stage 7 T5: pages from elsewhere -- an annotated page and an inheriting one inserted before the page and at the
        // end, and the page replaced by each; nothing where the tree is damaged or the page is refused (D7-21).
        {"page.insert",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayRestructurePages()) return out;
             out.push_back(std::make_unique<core::InsertPagesCommand>(page, payloadOf("assembly/annots-on-pages.pdf", 0)));
             out.push_back(std::make_unique<core::InsertPagesCommand>(document.pages().count(),
                                                                      payloadOf("assembly/inherit-resources.pdf", 2)));
             return out;
         }},
        {"page.replace",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page) || !document.permissions().mayAnnotate(page)) return out;
             out.push_back(std::make_unique<core::ReplacePagesCommand>(std::vector<int>{page},
                                                                       payloadOf("assembly/annots-on-pages.pdf", 1)));
             out.push_back(std::make_unique<core::ReplacePagesCommand>(std::vector<int>{page},
                                                                       payloadOf("assembly/inherit-resources.pdf", 0)));
             return out;
         }},
        // Stage 7 T9 (D7-15, D7-32): the page cropped to its middle, and given all five boxes; resized to A4 with its content
        // scaled and centred, and to a smaller size without; renumbered in roman numerals, and the page and the last with a
        // prefix; given a thumbnail. Each changes the page -- a removal of what a page does not have would change nothing,
        // and the harness refuses a command that does nothing (convention 22).
        {"page.crop",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page)) return out;
             const core::Page& shown = *document.pages().at(page);
             const core::PdfRect crop = shown.cropBox();
             const core::PdfRect middle{core::PdfPoint{crop.left() + crop.size.width / 4, crop.bottom() + crop.size.height / 4},
                                        core::PdfSize{crop.size.width / 2, crop.size.height / 2}};
             if (middle.size.width < core::kMinPageBoxPoints || middle.size.height < core::kMinPageBoxPoints) return out;
             out.push_back(std::make_unique<core::CropPagesCommand>(
                 std::vector<int>{page}, std::vector<core::PageBoxes>{core::PageBoxes{shown.mediaBox(), middle, {}, {}, {}}}));
             out.push_back(std::make_unique<core::CropPagesCommand>(
                 std::vector<int>{page}, std::vector<core::PageBoxes>{core::PageBoxes{shown.mediaBox(), crop, middle, middle, middle}}));
             return out;
         }},
        {"page.resize",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page)) return out;
             out.push_back(std::make_unique<core::ResizePagesCommand>(std::vector<int>{page}, core::PdfSize{595.276, 841.89}, true,
                                                                      core::ResizeAnchor::Centre));
             out.push_back(std::make_unique<core::ResizePagesCommand>(std::vector<int>{page}, core::PdfSize{300, 400}, false,
                                                                      core::ResizeAnchor::TopLeft));
             return out;
         }},
        {"page.renumber",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page)) return out;
             out.push_back(std::make_unique<core::RenumberPagesCommand>(std::vector<int>{page}, core::PageLabelStyle::RomanLower,
                                                                        QString(), 4));
             const int last = document.pages().count() - 1;
             if (last > page)
                 out.push_back(std::make_unique<core::RenumberPagesCommand>(std::vector<int>{page, last}, core::PageLabelStyle::Decimal,
                                                                            QStringLiteral("A-"), 7));
             return out;
         }},
        {"page.thumbnails",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page)) return out;
             core::PageThumbnail thumbnail{4, 5, QByteArray(4 * 5 * 3, '\x7f')};
             out.push_back(std::make_unique<core::SetEmbeddedThumbnailsCommand>(std::vector<int>{page},
                                                                                std::vector<core::PageThumbnail>{thumbnail}));
             return out;
         }},
        // Stage 7 T11 (D7-10): the six bookmark commands, once per file (page 0) -- each over what the file's outline
        // offers: a new item at the top and one under the first item, a rename and a restyle, a delete each way, a move
        // under the first item and one out to the top, a destination and an action, a generated tree.
        {"bookmark.create",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!outlineEditable(document) || page != 0) return out;
             const core::Outline& outline = document.outline();
             out.push_back(std::make_unique<core::CreateBookmarkCommand>(
                 core::OutlinePosition{{}, static_cast<int>(outline.roots().size())},
                 std::vector<core::OutlineItem>{reversibilityBookmark(document.pages().count() - 1, 0)}));
             if (!outline.isEmpty())
                 out.push_back(std::make_unique<core::CreateBookmarkCommand>(
                     core::OutlinePosition{outline.roots().front().id, 0}, std::vector<core::OutlineItem>{reversibilityBookmark(0, 1)}));
             return out;
         }},
        {"bookmark.edit",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!outlineEditable(document) || page != 0 || document.outline().isEmpty()) return out;
             for (const core::OutlineItem* item : document.outline().preorder()) {
                 core::EditBookmarkCommand::Properties renamed = core::EditBookmarkCommand::Properties::of(*item);
                 renamed.title += QStringLiteral(" (改)");
                 out.push_back(std::make_unique<core::EditBookmarkCommand>(item->id, renamed));
                 core::EditBookmarkCommand::Properties styled = core::EditBookmarkCommand::Properties::of(*item);
                 styled.bold = !styled.bold;
                 styled.open = !styled.open;
                 styled.colour = std::array<double, 3>{0.0, 0.5, 1.0};
                 out.push_back(std::make_unique<core::EditBookmarkCommand>(item->id, styled));
                 break;
             }
             return out;
         }},
        {"bookmark.delete",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!outlineEditable(document) || page != 0 || document.outline().isEmpty()) return out;
             const core::OutlineItemId first = document.outline().roots().front().id;
             out.push_back(std::make_unique<core::DeleteBookmarkCommand>(std::vector<core::OutlineItemId>{first}, false));
             out.push_back(std::make_unique<core::DeleteBookmarkCommand>(std::vector<core::OutlineItemId>{first}, true));
             return out;
         }},
        {"bookmark.reparent",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!outlineEditable(document) || page != 0) return out;
             const std::vector<core::OutlineItem>& roots = document.outline().roots();
             if (roots.size() >= 2)
                 out.push_back(std::make_unique<core::ReparentBookmarkCommand>(
                     roots.back().id, core::OutlinePosition{roots.front().id, static_cast<int>(roots.front().children.size())}));
             if (!roots.empty() && !roots.front().children.empty())
                 out.push_back(std::make_unique<core::ReparentBookmarkCommand>(roots.front().children.front().id,
                                                                               core::OutlinePosition{{}, 0}));
             return out;
         }},
        {"bookmark.setTarget",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!outlineEditable(document) || page != 0 || document.outline().isEmpty()) return out;
             const core::OutlineItemId first = document.outline().roots().front().id;
             core::Destination at;
             at.pageIndex = document.pages().count() - 1;
             at.fit = core::Destination::Fit::XYZ;
             at.hasY = true;
             at.y = 500;
             out.push_back(std::make_unique<core::SetBookmarkTargetCommand>(first, core::OutlineAction::goTo(at)));
             core::OutlineAction uri;
             uri.kind = core::OutlineAction::Kind::Uri;
             uri.uri = QStringLiteral("https://example.com/reversibility");
             out.push_back(std::make_unique<core::SetBookmarkTargetCommand>(first, uri));
             return out;
         }},
        {"bookmark.generate",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!outlineEditable(document) || page != 0) return out;
             core::OutlineItem top = reversibilityBookmark(0, 2);
             top.children.push_back(reversibilityBookmark(document.pages().count() - 1, 3));
             top.openByDefault = true;
             out.push_back(std::make_unique<core::GenerateBookmarksCommand>(core::OutlinePosition{}, std::vector<core::OutlineItem>{top},
                                                                            core::GenerateBookmarksCommand::Source::Headings));
             return out;
         }},
        // Stage 7 T12 (D7-35): a named destination made from a view of the last page; the first one renamed and deleted
        // -- with every link and bookmark that names it changed in the same command.
        {"destination.create",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.destinations().status() || page != 0) return out;
             core::NamedDestination entry;
             entry.name = QStringLiteral("reversibility-made");
             entry.destination.pageIndex = document.pages().count() - 1;
             entry.destination.fit = core::Destination::Fit::XYZ;
             entry.destination.hasY = true;
             entry.destination.y = 500;
             out.push_back(std::make_unique<core::CreateDestinationCommand>(entry));
             return out;
         }},
        {"destination.rename",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.destinations().status() || page != 0 || document.destinations().isEmpty()) return out;
             out.push_back(std::make_unique<core::RenameDestinationCommand>(document.destinations().all().front().name,
                                                                            QStringLiteral("reversibility-renamed")));
             return out;
         }},
        {"destination.delete",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.destinations().status() || page != 0 || document.destinations().isEmpty()) return out;
             out.push_back(std::make_unique<core::DeleteDestinationCommand>(
                 std::vector<QString>{document.destinations().all().front().name}));
             return out;
         }},
        // Stage 7 T14: a header and a footer on the page -- added, and as an UPDATE (every RawPage header taken off first,
        // none here) -- and a Bates number.
        {"headerFooter.apply",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page)) return out;
             for (const bool replace : {false, true}) {
                 core::HeaderFooterSpec spec = reversibilityHeader(page);
                 spec.shrink = replace;   // with its wrapper scaling the content, once
                 out.push_back(std::make_unique<core::ApplyHeaderFooterCommand>(spec, reversibilityFields(), replace));
             }
             return out;
         }},
        {"bates.apply",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page)) return out;
             out.push_back(std::make_unique<core::ApplyBatesCommand>(reversibilityBates(page), reversibilityFields()));
             return out;
         }},
        // A REMOVE needs something to remove, and no corpus file carries a RawPage decoration: each is run behind an apply
        // of its own kind on the page (`AppliedThenRemoved`). What that leaves out (convention 19): a remove whose revert
        // were wrong only for a decoration on DISK -- `tst_decoration`'s undo-after-save case is that one.
        {"headerFooter.remove",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page)) return out;
             out.push_back(std::make_unique<AppliedThenRemoved>(
                 std::make_unique<core::ApplyHeaderFooterCommand>(reversibilityHeader(page), reversibilityFields()),
                 std::make_unique<core::ApplyBatesCommand>(reversibilityBates(page), reversibilityFields()),
                 std::make_unique<core::RemoveHeaderFooterCommand>()));
             return out;
         }},
        // Stage 7 T15 (D7-45): on the page, a print-only text watermark behind it and a tiled image one in front; and a
        // removal of ONE chosen beside another, which it must leave, and of every one beside a header.
        {"watermark.apply",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page)) return out;
             out.push_back(std::make_unique<core::ApplyWatermarkCommand>(reversibilityText(page)));
             out.push_back(std::make_unique<core::ApplyWatermarkCommand>(reversibilityImage(page)));
             return out;
         }},
        {"watermark.remove",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page)) return out;
             const QString chosen(32, QLatin1Char('9'));
             out.push_back(std::make_unique<AppliedThenRemoved>(
                 std::make_unique<core::ApplyWatermarkCommand>(reversibilityText(page), std::vector<QString>{}, chosen),
                 std::make_unique<core::ApplyWatermarkCommand>(reversibilityImage(page)),
                 std::make_unique<core::RemoveWatermarkCommand>(std::vector<QString>{chosen})));
             out.push_back(std::make_unique<AppliedThenRemoved>(
                 std::make_unique<core::ApplyWatermarkCommand>(reversibilityImage(page)),
                 std::make_unique<core::ApplyHeaderFooterCommand>(reversibilityHeader(page), reversibilityFields()),
                 std::make_unique<core::RemoveWatermarkCommand>()));
             return out;
         }},
        // Stage 7 T17 (D7-9): on a document whose layers may be edited -- most have none, and a create adds the first -- a
        // group created, the first group a person sees deleted, merged into the second, and given new properties.
        {"layer.create",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.layers().status() || page != 0) return out;
             core::Layer layer;
             layer.id = core::LayerId::ofCreated(QStringLiteral("reversibility-layer"));
             layer.name = QStringLiteral("Reversibility");
             layer.print = core::LayerUsage::Off;
             out.push_back(std::make_unique<core::CreateLayerCommand>(layer, core::LayerId{}));
             return out;
         }},
        {"layer.delete",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const std::vector<core::LayerId> shown = editableLayers(document);
             if (page != 0 || shown.empty()) return out;
             out.push_back(std::make_unique<core::DeleteLayerCommand>(std::vector<core::LayerId>{shown.front()}));
             return out;
         }},
        {"layer.merge",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const std::vector<core::LayerId> shown = editableLayers(document);
             if (page != 0 || shown.size() < 2) return out;
             out.push_back(std::make_unique<core::MergeLayersCommand>(std::vector<core::LayerId>{shown.front()}, shown[1]));
             return out;
         }},
        {"layer.setProperties",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const std::vector<core::LayerId> shown = editableLayers(document);
             if (page != 0 || shown.empty()) return out;
             core::LayerProperties properties = core::LayerProperties::of(document.layers(), shown.front());
             properties.name = QStringLiteral("Reversibility renamed");
             properties.locked = !properties.locked;
             properties.defaultOn = !properties.defaultOn;
             properties.exportUsage = core::LayerUsage::Off;
             if (shown.size() >= 2) properties.exclusiveWith = {shown[1]};
             out.push_back(std::make_unique<core::SetLayerPropertiesCommand>(shown.front(), properties));
             return out;
         }},
        // Stage 7 T18 (D7-48): on a document whose tags may be edited -- a language on every one, tagged or not -- the
        // first element retyped, the last element moved to the front of the top level, a language on the document and
        // on the first element.
        {"tag.retype",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const std::vector<core::TagElementId> tags = editableTags(document);
             if (page != 0 || tags.empty()) return out;
             const QString type = document.tags().find(tags.front())->type == QLatin1String("Div") ? QStringLiteral("Sect") : QStringLiteral("Div");
             out.push_back(std::make_unique<core::RetagElementCommand>(tags.front(), type));
             return out;
         }},
        {"tag.move",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const std::vector<core::TagElementId> tags = editableTags(document);
             if (page != 0 || tags.size() < 2) return out;
             const std::vector<core::TagElementId> top = document.tags().elementKids(core::kTagRoot);
             if (!top.empty() && top.front() == tags.back()) return out;   // already where the move would put it
             out.push_back(std::make_unique<core::MoveStructureElementCommand>(tags.back(), core::kTagRoot, 0));
             return out;
         }},
        {"tag.setLanguage",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (page != 0 || !document.tags().status()) return out;
             const QString language = document.tags().language() == QLatin1String("fr-CA") ? QStringLiteral("de") : QStringLiteral("fr-CA");
             out.push_back(std::make_unique<core::SetStructureLanguageCommand>(core::kTagRoot, language));
             const std::vector<core::TagElementId> tags = editableTags(document);
             if (!tags.empty()) {
                 const QString own = document.tags().find(tags.front())->language == QLatin1String("ja") ? QString() : QStringLiteral("ja");
                 out.push_back(std::make_unique<core::SetStructureLanguageCommand>(tags.front(), own));
             }
             return out;
         }},
        // Stage 8 T5 (D8-8): on a document whose metadata may be edited, the title and the author set and a custom key
        // added -- both halves -- and, where it has a packet that parses, the packet typed as text with its keywords changed.
        // Stage 8 T6 (D8-11): the page's comments and fields flattened on screen -- where the planner finds anything to do.
        {"content.flatten",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page) || !document.permissions().mayAnnotate(page)) return out;
             core::FlattenOptions options;
             options.pages = {page};
             if (!core::planFlatten(document, options)) return out;
             out.push_back(std::make_unique<core::FlattenContentCommand>(options));
             return out;
         }},
        {"metadata.edit",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (page != 0 || document.metadata().refusal || !document.permissions().may(core::Operation::EditMetadata))
                 return out;
             core::MetadataEdit edit;
             edit.fields = {{core::Metadata::Field::Title, QStringLiteral("Reversibility — Über")},
                            {core::Metadata::Field::Author, QStringLiteral("R. Ünder")}};
             std::vector<core::InfoEntry> custom = document.metadata().custom;
             custom.push_back(core::InfoEntry{QStringLiteral("RawPage reversibility"), QStringLiteral("yes")});
             edit.custom = std::move(custom);
             out.push_back(std::make_unique<core::EditMetadataCommand>(std::move(edit)));
             if (document.metadata().xmp.isParsed()) {
                 auto typed = document.metadata().xmp.withValues({{core::XmpField::Keywords, QStringLiteral("typed by hand")}});
                 if (typed && typed.value() != document.metadata().xmp.bytes()) {
                     core::MetadataEdit packet;
                     packet.packet = typed.value();
                     out.push_back(std::make_unique<core::EditMetadataCommand>(std::move(packet)));
                 }
             }
             return out;
         }},
        // Stage 9 T5 (D9-1, D9-4): every field with a widget on the page given a new value in ONE command -- a text, the other
        // state of a check box, another radio button, another choice -- where the form may be filled. A field the sink
        // cannot write by construction is left out: not an object, a widget written inline or with no rectangle, a password.
        {"form.setValues",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.forms().status() || !document.permissions().may(core::Operation::FillForm)) return out;
             std::vector<core::FieldValueChange> changes;
             for (const core::FormField& field : document.forms().fields()) {
                 if (field.id.kind != core::FieldId::Kind::Object || field.widgets.empty() || field.isPassword()) continue;
                 bool here = false;
                 bool writable = true;
                 for (const core::FieldWidget& widget : field.widgets) {
                     here = here || widget.page == page;
                     writable = writable && widget.object >= 0 && widget.hasRect && widget.rect.size.width > 1 && widget.rect.size.height > 1;
                 }
                 if (!here || !writable) continue;
                 core::FieldValueChange change;
                 change.id = field.id;
                 switch (field.type) {
                 case core::FieldType::Text: {
                     QString text = QStringLiteral("Reversibility \u00dc");
                     if (field.maxLen && *field.maxLen > 0) text = text.left(*field.maxLen);
                     change.value = core::FieldValue{core::ValueForm::Text, {text}};
                     break;
                 }
                 case core::FieldType::CheckBox: {
                     const QString on = field.onState(0);
                     change.value = core::FieldValue{core::ValueForm::Name, {field.value.first() == on ? QStringLiteral("Off") : on}};
                     break;
                 }
                 case core::FieldType::RadioButton: {
                     QString pick;
                     for (int w = static_cast<int>(field.widgets.size()) - 1; w >= 0 && pick.isEmpty(); --w)
                         if (field.onState(w) != field.value.first()) pick = field.onState(w);
                     if (pick.isEmpty()) continue;
                     change.value = core::FieldValue{core::ValueForm::Name, {pick}};
                     break;
                 }
                 case core::FieldType::ComboBox:
                 case core::FieldType::ListBox: {
                     QString pick = field.type == core::FieldType::ComboBox && field.options.empty() ? QStringLiteral("Reversibility") : QString();
                     for (const core::FieldOption& option : field.options)
                         if (pick.isEmpty() && !field.value.items.contains(option.exportValue)) pick = option.exportValue;
                     if (pick.isEmpty()) continue;
                     change.value = core::FieldValue{core::ValueForm::Text, {pick}};
                     break;
                 }
                 default:
                     continue;
                 }
                 if (!core::SetFieldValuesCommand::fits(field, *change.value)) continue;
                 changes.push_back(std::move(change));
             }
             // Stage 9 T9 (D9-4): and the same fields' PROPERTIES alone -- hidden, read-only, a fill colour that has each
             // drawn again -- in a second command: `/F`, `/Ff` and `/MK` written and put back.
             std::vector<core::FieldValueChange> properties;
             for (const core::FieldValueChange& change : changes) {
                 core::FieldValueChange set;
                 set.id = change.id;
                 set.properties.visibility = 1;
                 set.properties.readOnly = true;
                 set.properties.fillColour = QStringLiteral("RGB 1 1 0.5");
                 properties.push_back(std::move(set));
             }
             if (!changes.empty()) out.push_back(std::make_unique<core::SetFieldValuesCommand>(std::move(changes)));
             if (!properties.empty()) out.push_back(std::make_unique<core::SetFieldValuesCommand>(std::move(properties)));
             return out;
         }},
        // Stage 9 T9 (D9-20): the form cleared when the document opens turned over -- on a document that does not, on; on
        // one that does, off -- once per file, on its first page.
        {"form.setOpenAction",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (page != 0 || !document.forms().hasForm() || !document.forms().status()
                 || !document.permissions().may(core::Operation::FillForm))
                 return out;
             out.push_back(std::make_unique<core::SetFormOpenActionCommand>(!document.forms().clearsOnOpen()));
             return out;
         }},
        {"bates.remove",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.permissions().mayEditPage(page)) return out;
             out.push_back(std::make_unique<AppliedThenRemoved>(
                 std::make_unique<core::ApplyBatesCommand>(reversibilityBates(page), reversibilityFields()),
                 std::make_unique<core::ApplyHeaderFooterCommand>(reversibilityHeader(page), reversibilityFields()),
                 std::make_unique<core::RemoveBatesCommand>()));
             return out;
         }},
        // Stage 6 T3: a highlight on the page -- a set of one, and a set of two on one page.
        {"annot.add",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (!document.annotations().status()) return out;
             const auto make = [page](double y) {
                 core::Annotation a = core::newAnnotation(core::AnnotationSubtype::Highlight, page,
                                                          QStringLiteral("Reversibility"), 1791504000);
                 a.quadPoints = {36, y + 12, 136, y + 12, 36, y, 136, y};
                 a.rect = *core::boundsOfPoints(a.quadPoints);
                 a.color = {1, 1, 0};
                 return a;
             };
             out.push_back(std::make_unique<core::AddAnnotationCommand>(std::vector<core::Annotation>{make(36)}));
             out.push_back(std::make_unique<core::AddAnnotationCommand>(std::vector<core::Annotation>{make(36), make(60)}));
             // Stage 6 T6: a NOTE AND ITS POP-UP, which name each other, and a REPLACE -- a caret with an
             // underline, squiggly and strikeout in its group -- each one command, as the tools make them.
             core::Annotation note = core::newAnnotation(core::AnnotationSubtype::Text, page,
                                                         QStringLiteral("Reversibility"), 1791504000);
             note.rect = core::PdfRect{core::PdfPoint{36, 80}, core::PdfSize{20, 20}};
             note.icon = QStringLiteral("Comment");
             note.flags = core::AnnotationFlag::Print | core::AnnotationFlag::NoZoom | core::AnnotationFlag::NoRotate;
             core::Annotation popup = core::newAnnotation(core::AnnotationSubtype::Popup, page, QString(), 1791504000);
             popup.rect = core::PdfRect{core::PdfPoint{60, 0}, core::PdfSize{200, 100}};
             popup.hasAppearance = false;
             popup.open = false;
             popup.parent = note.id;
             note.popup = popup.id;
             out.push_back(std::make_unique<core::AddAnnotationCommand>(std::vector<core::Annotation>{note, popup}));
             core::Annotation caret = core::newAnnotation(core::AnnotationSubtype::Caret, page,
                                                          QStringLiteral("Reversibility"), 1791504000);
             caret.rect = core::PdfRect{core::PdfPoint{133, 36}, core::PdfSize{6, 8}};
             caret.contents = QStringLiteral("replacement");
             std::vector<core::Annotation> group{caret};
             for (const core::AnnotationSubtype kind : {core::AnnotationSubtype::StrikeOut, core::AnnotationSubtype::Underline,
                                                        core::AnnotationSubtype::Squiggly}) {
                 core::Annotation mark = core::newAnnotation(kind, page, QStringLiteral("Reversibility"), 1791504000);
                 mark.quadPoints = {36, 48, 136, 48, 36, 36, 136, 36};
                 mark.rect = *core::markupRect(mark.quadPoints);
                 mark.inReplyTo = caret.id;
                 mark.replyType = core::ReplyType::Group;
                 group.push_back(std::move(mark));
             }
             out.push_back(std::make_unique<core::AddAnnotationCommand>(std::move(group)));
             // Stage 7 T12 (D7-12, guide A-88): LINKS -- one to the last page with a visible dashed border and a highlight,
             // one from a line of text to a web address -- through the same command as every other annotation.
             {
                 core::Destination last;
                 last.pageIndex = document.pages().count() - 1;
                 last.fit = core::Destination::Fit::Fit;
                 core::Annotation toPage = core::newLink(page, core::PdfRect{core::PdfPoint{36, 120}, core::PdfSize{120, 14}}, {},
                                                         core::OutlineAction::goTo(last), QStringLiteral("Reversibility"), 1791504000);
                 toPage.borderWidth = 1.0;
                 toPage.borderStyle = QStringLiteral("D");
                 toPage.dashPattern = {3, 2};
                 toPage.color = {0, 0, 1};
                 toPage.highlight = QStringLiteral("O");
                 core::OutlineAction web;
                 web.kind = core::OutlineAction::Kind::Uri;
                 web.uri = QStringLiteral("https://example.com/reversibility");
                 const std::vector<double> quads{36, 154, 136, 154, 36, 142, 136, 142};
                 core::Annotation toWeb = core::newLink(page, *core::boundsOfPoints(quads), quads, web,
                                                        QStringLiteral("Reversibility"), 1791504000);
                 out.push_back(std::make_unique<core::AddAnnotationCommand>(std::vector<core::Annotation>{toPage, toWeb}));
             }
             // Stage 6 T7: TYPED TEXT -- a box, a callout and a typewriter, Latin and CJK, as one set and fitted
             // as the overlay fits them (a box and its fonts, written once per compose).
             std::vector<core::Annotation> typedSet;
             for (const auto& [intent, text] : {std::pair{QString(), QStringLiteral("A text box")},
                                               std::pair{QStringLiteral("FreeTextCallout"), QStringLiteral("\u4E2D\u6587 callout")},
                                               std::pair{QStringLiteral("FreeTextTypeWriter"), QStringLiteral("typed")}}) {
                 core::Annotation a = core::newAnnotation(core::AnnotationSubtype::FreeText, page,
                                                          QStringLiteral("Reversibility"), 1791504000);
                 a.intent = intent;
                 a.contents = text;
                 a.color = {1, 0, 0};
                 a.borderWidth = intent == QLatin1String("FreeTextTypeWriter") ? 0.0 : 1.0;
                 a.defaultAppearance = core::freeTextDefaultAppearance(core::TypedFont::Helvetica, 12, a.color);
                 a.rect = core::freeTextBoxAt(core::PdfPoint{200, 300.0 - 60 * static_cast<double>(typedSet.size())}, 150, 20, 0);
                 if (intent == QLatin1String("FreeTextCallout")) {
                     a.lineEndings = {QStringLiteral("OpenArrow")};
                     a.callout = core::calloutLeader(core::PdfPoint{120, 200}, a.rect);
                 }
                 const core::Result<core::Annotation> fitted = core::fittedFreeText(a, core::TypedFont::Traditional);
                 if (fitted) typedSet.push_back(fitted.value());
             }
             out.push_back(std::make_unique<core::AddAnnotationCommand>(std::move(typedSet)));
             // Stage 6 T8: THE DRAWING KINDS -- a line, an arrow, a dashed rectangle, a filled oval under a blend, a
             // polygon, a polyline with heads, a cloud and an ink of two strokes -- as one set, fitted as the tools
             // fit them.
             std::vector<core::Annotation> drawn;
             const auto shape = [page](core::AnnotationSubtype kind) {
                 core::Annotation a = core::newAnnotation(kind, page, QStringLiteral("Reversibility"), 1791504000);
                 a.color = {0, 0, 1};
                 a.borderWidth = 2.0;
                 a.borderStyle = QStringLiteral("S");
                 return a;
             };
             core::Annotation line = shape(core::AnnotationSubtype::Line);
             line.line = {40, 400, 140, 420};
             drawn.push_back(line);
             core::Annotation arrow = line;
             arrow.nm = core::newAnnotationName();
             arrow.id = core::AnnotationId::ofCreated(arrow.nm);
             arrow.lineEndings = {QStringLiteral("None"), QStringLiteral("OpenArrow")};
             drawn.push_back(arrow);
             core::Annotation rectangle = shape(core::AnnotationSubtype::Square);
             rectangle.rect = core::PdfRect{core::PdfPoint{160, 380}, core::PdfSize{60, 40}};
             rectangle.borderStyle = QStringLiteral("D");
             rectangle.dashPattern = core::dashFor(core::LineStyle::Dashed, 2.0);
             drawn.push_back(rectangle);
             core::Annotation oval = shape(core::AnnotationSubtype::Circle);
             oval.rect = core::PdfRect{core::PdfPoint{240, 380}, core::PdfSize{60, 40}};
             oval.interiorColor = {1, 1, 0.8};
             oval.blendMode = QStringLiteral("Multiply");
             drawn.push_back(oval);
             core::Annotation polygon = shape(core::AnnotationSubtype::Polygon);
             polygon.vertices = {40, 300, 100, 340, 120, 290};
             drawn.push_back(polygon);
             core::Annotation polyline = shape(core::AnnotationSubtype::PolyLine);
             polyline.vertices = {140, 300, 180, 340, 220, 300};
             polyline.lineEndings = {QStringLiteral("Circle"), QStringLiteral("ClosedArrow")};
             drawn.push_back(polyline);
             core::Annotation cloud = shape(core::AnnotationSubtype::Polygon);
             cloud.vertices = {240, 290, 320, 290, 320, 340, 240, 340};
             cloud.cloudIntensity = 1.0;
             cloud.intent = QStringLiteral("PolygonCloud");
             drawn.push_back(cloud);
             core::Annotation ink = shape(core::AnnotationSubtype::Ink);
             ink.borderStyle.clear();
             ink.inkList = {{40, 200, 50, 220, 70, 210, 80, 240}, {40, 180, 120, 190}};
             drawn.push_back(ink);
             for (core::Annotation& a : drawn) {
                 if (const std::optional<core::Annotation> fitted = core::fittedShape(a)) a = *fitted;
             }
             out.push_back(std::make_unique<core::AddAnnotationCommand>(std::move(drawn)));
             // Stage 6 T10 (D6-16): STAMPS -- a standard one, a dynamic one with its lines baked, one turned 30
             // degrees, and the same IMAGE twice (one picture in the update) -- as one set, as the tool makes them.
             std::vector<core::Annotation> stamps;
             if (core::Result<core::Annotation> a = core::newStandardStamp(QStringLiteral("Confidential"), page,
                                                                           core::PdfPoint{120, 520}, QStringLiteral("Reversibility"), 1791504000))
                 stamps.push_back(a.value());
             if (core::Result<core::Annotation> a = core::newDynamicStamp(QStringLiteral("DynamicReceived"), page,
                                                                          core::PdfPoint{320, 520}, QStringLiteral("Reversibility"), 1791504000, 3600))
                 stamps.push_back(a.value());
             if (core::Result<core::Annotation> a = core::newStandardStamp(QStringLiteral("Draft"), page,
                                                                           core::PdfPoint{120, 460}, QStringLiteral("Reversibility"), 1791504000)) {
                 if (core::Result<core::Annotation> turned = core::rotatedStamp(a.value(), 30)) stamps.push_back(turned.value());
             }
             QByteArray rgb, alpha;
             for (int i = 0; i < 12 * 8; ++i) {
                 rgb.append(static_cast<char>(i * 2)).append(static_cast<char>(200)).append(static_cast<char>(255 - i * 2));
                 alpha.append(static_cast<char>(i % 2 == 0 ? 255 : 90));
             }
             if (const core::Result<core::StampImage> image = core::stampImageFromPixels(12, 8, rgb, alpha)) {
                 for (const double x : {320.0, 420.0}) {
                     if (core::Result<core::Annotation> a = core::newImageStamp(image.value(), QStringLiteral("Swatch"), page,
                                                                                core::PdfPoint{x, 460}, QStringLiteral("Reversibility"), 1791504000))
                         stamps.push_back(a.value());
                 }
             }
             // Stage 7 T13 (D7-36): a PAGE stamp -- refs-every-kind.pdf's page 3, its graph one in the update -- placed
             // twice, once turned.
             if (const std::optional<core::StampPage>& three = pageThree()) {
                 for (const int turn : {0, 90}) {
                     if (core::Result<core::Annotation> a = core::newPageStamp(*three, QStringLiteral("P-0003"), page,
                                                                               core::PdfPoint{220.0 + turn, 380}, QStringLiteral("Reversibility"), 1791504000)) {
                         if (core::Result<core::Annotation> turned = core::rotatedStamp(a.value(), turn)) stamps.push_back(turned.value());
                     }
                 }
             }
             out.push_back(std::make_unique<core::AddAnnotationCommand>(std::move(stamps)));
             return out;
         }},
        // Every annotation the page owns as ONE set, and its first alone -- including, on
        // annots-direct.pdf, a direct dictionary and an annotation two pages list.
        {"annot.delete",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const core::AnnotationStore& store = document.annotations();
             if (!store.status()) return out;
             std::vector<core::AnnotationId> ids;
             for (const std::size_t index : store.onPage(page)) ids.push_back(store.at(index).id);
             if (ids.empty()) return out;
             out.push_back(std::make_unique<core::DeleteAnnotationCommand>(ids));
             if (ids.size() > 1)
                 out.push_back(std::make_unique<core::DeleteAnnotationCommand>(std::vector<core::AnnotationId>{ids.front()}));
             return out;
         }},
        // Stage 6 T5 -- the four that change annotations IN PLACE, each over what the page owns.
        // A MOVE of every annotation the page owns as one set, and of its first alone: every kind can be
        // moved, because its appearance goes with its rectangle (D6-5).
        {"annot.move",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const std::vector<core::AnnotationId> ids = ownedIds(document, page);
             if (ids.empty()) return out;
             out.push_back(std::make_unique<core::MoveAnnotationCommand>(ids, 7.5, -12.25, kEditInstant));
             out.push_back(std::make_unique<core::MoveAnnotationCommand>(std::vector<core::AnnotationId>{ids.front()},
                                                                         -3.0, 0.0, kEditInstant));
             return out;
         }},
        // NEW TEXT on every annotation -- and, since T7, on free text, which is REDRAWN with it: each one this
        // build can draw (a `/DA` in a face it does not draw is refused, and is not what this sweep is about).
        {"annot.edit",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const core::AnnotationStore& store = document.annotations();
             if (!store.status()) return out;
             std::vector<core::Annotation> after;
             for (const std::size_t index : store.onPage(page)) {
                 core::Annotation a = store.at(index);
                 a.contents = a.contents + QStringLiteral(" (edited)");
                 a.modified = core::PdfDate::fromUtcSeconds(kEditInstant);
                 if (a.subtype == core::AnnotationSubtype::FreeText && !pdf::ops::AppearanceStreamBuilder::normal(a)) continue;
                 after.push_back(std::move(a));
             }
             if (after.empty()) return out;
             out.push_back(std::make_unique<core::EditAnnotationCommand>(after));
             // Stage 7 T12 (guide A-88): every LINK on the page sent somewhere else -- the last page, then a web address.
             std::vector<core::Annotation> retargeted, toWeb;
             for (const std::size_t index : store.onPage(page)) {
                 core::Annotation a = store.at(index);
                 if (a.subtype != core::AnnotationSubtype::Link) continue;
                 core::Destination last;
                 last.pageIndex = document.pages().count() - 1;
                 last.fit = core::Destination::Fit::FitH;
                 last.hasY = true;
                 last.y = 700;
                 a.action = core::OutlineAction::goTo(last);
                 retargeted.push_back(a);
                 a.action = core::OutlineAction{};
                 a.action.kind = core::OutlineAction::Kind::Uri;
                 a.action.uri = QStringLiteral("https://example.com/retargeted");
                 toWeb.push_back(std::move(a));
             }
             if (!retargeted.empty()) {
                 out.push_back(std::make_unique<core::EditAnnotationCommand>(retargeted));
                 out.push_back(std::make_unique<core::EditAnnotationCommand>(toWeb));
             }
             return out;
         }},
        // A NEW COLOUR on the page's highlights, the one kind this build redraws; an opacity on them too.
        {"annot.setAppearance",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const core::AnnotationStore& store = document.annotations();
             if (!store.status()) return out;
             std::vector<core::AnnotationId> ids;
             std::vector<core::AnnotationId> shapes;
             std::vector<core::AnnotationId> stamps;
             for (const std::size_t index : store.onPage(page)) {
                 const core::Annotation& a = store.at(index);
                 if (a.subtype == core::AnnotationSubtype::Highlight && a.quadPoints.size() >= 8) ids.push_back(a.id);
                 // Stage 6 T8: the drawing kinds this build redraws -- not a measurement, whose readout is T12's.
                 const bool drawing = a.subtype == core::AnnotationSubtype::Square || a.subtype == core::AnnotationSubtype::Circle
                                      || a.subtype == core::AnnotationSubtype::Line || a.subtype == core::AnnotationSubtype::Polygon
                                      || a.subtype == core::AnnotationSubtype::PolyLine || a.subtype == core::AnnotationSubtype::Ink;
                 if (drawing && !a.intent.endsWith(QLatin1String("Dimension")) && pdf::ops::AppearanceStreamBuilder::normal(a))
                     shapes.push_back(a.id);
                 // Stage 6 T10: a stamp RawPage can redraw -- the corpus's /Approved among them -- recoloured as one set.
                 if (a.subtype == core::AnnotationSubtype::Stamp && core::stampKind(a) != core::StampKind::Foreign)
                     stamps.push_back(a.id);
             }
             if (!ids.empty()) {
                 core::AnnotationAppearance appearance;
                 appearance.color = std::vector<double>{0.25, 0.5, 0.75};
                 appearance.opacity = 0.3;
                 out.push_back(std::make_unique<core::SetAnnotationAppearanceCommand>(ids, appearance, kEditInstant));
             }
             // T8: a dashed, wider, multiplied outline in a new colour on every shape the page owns, as one set.
             if (!shapes.empty()) {
                 core::AnnotationAppearance appearance;
                 appearance.color = std::vector<double>{0.6, 0.1, 0.1};
                 appearance.borderWidth = 3.0;
                 appearance.lineStyle = core::LineStyle::Dashed;
                 appearance.blendMode = core::ToolBlend::Multiply;
                 out.push_back(std::make_unique<core::SetAnnotationAppearanceCommand>(shapes, appearance, kEditInstant));
             }
             if (!stamps.empty()) {
                 core::AnnotationAppearance appearance;
                 appearance.color = std::vector<double>{0.4, 0.1, 0.6};
                 appearance.opacity = 0.6;
                 out.push_back(std::make_unique<core::SetAnnotationAppearanceCommand>(stamps, appearance, kEditInstant));
             }
             return out;
         }},
        // EVERY LOCK set on what the page owns, and every lock cleared -- whichever changes something.
        {"annot.lock",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const core::AnnotationStore& store = document.annotations();
             const std::vector<core::AnnotationId> ids = ownedIds(document, page);
             if (ids.empty()) return out;
             bool anyUnlocked = false;
             bool anyLocked = false;
             for (const std::size_t index : store.onPage(page)) {
                 const std::uint32_t locks = store.at(index).flags & core::LockAnnotationCommand::kLockFlags;
                 anyUnlocked = anyUnlocked || locks != core::LockAnnotationCommand::kLockFlags;
                 anyLocked = anyLocked || locks != 0;
             }
             if (anyUnlocked)
                 out.push_back(std::make_unique<core::LockAnnotationCommand>(ids, core::LockAnnotationCommand::kLockFlags, 0, kEditInstant));
             if (anyLocked)
                 out.push_back(std::make_unique<core::LockAnnotationCommand>(ids, 0, core::LockAnnotationCommand::kLockFlags, kEditInstant));
             return out;
         }},
        // Stage 6 T9 (D6-12): a REPLY to the first comment the page owns, and one to each of its first two as one
        // set -- not to a pop-up, a state reply or a ReadOnly one (D6-27), which the command refuses.
        {"annot.reply",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const std::vector<core::Annotation> parents = answerable(document, page);
             if (parents.empty()) return out;
             const core::Page* sheet = document.pages().at(page);
             const core::PdfRect box = sheet ? sheet->cropBox() : core::PdfRect{core::PdfPoint{0, 0}, core::PdfSize{612, 792}};
             const auto make = [&](const core::Annotation& parent) {
                 return core::newReply(parent, box, QStringLiteral("A reply (Zoë)"), {1, 1, 0},
                                       QStringLiteral("Reversibility"), kEditInstant);
             };
             out.push_back(std::make_unique<core::ReplyToAnnotationCommand>(std::vector<core::Annotation>{make(parents.front())}));
             if (parents.size() > 1)
                 out.push_back(std::make_unique<core::ReplyToAnnotationCommand>(
                     std::vector<core::Annotation>{make(parents[0]), make(parents[1])}));
             return out;
         }},
        // A REVIEW STATUS on the first, and a CHECKMARK on every one the page owns as one set.
        {"annot.setStatus",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const std::vector<core::Annotation> parents = answerable(document, page);
             if (parents.empty()) return out;
             out.push_back(std::make_unique<core::SetAnnotationStatusCommand>(std::vector<core::Annotation>{core::newStateReply(
                 parents.front(), QStringLiteral("Review"), QStringLiteral("Accepted"), QStringLiteral("Reversibility"), kEditInstant)}));
             std::vector<core::Annotation> marks;
             for (const core::Annotation& parent : parents)
                 marks.push_back(core::newStateReply(parent, QStringLiteral("Marked"), QStringLiteral("Marked"),
                                                     QStringLiteral("Reversibility"), kEditInstant));
             out.push_back(std::make_unique<core::SetAnnotationStatusCommand>(std::move(marks)));
             return out;
         }},
        // Stage 6 T11 (D6-17): a file attached to the document -- one, and a set of two with the second empty --
        // under keys the document does not hold, once per document (the page does not matter to an attachment).
        {"attachment.add",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (page != 0 || !document.attachments().status()) return out;
             const core::Attachments& held = document.attachments();
             const QString first = held.uniqueKey(QStringLiteral("reversibility.txt"));
             out.push_back(std::make_unique<core::AddAttachmentCommand>(std::vector<core::DocumentAttachment>{
                 {first, core::newEmbeddedFile(first, QByteArray("attached for the property test\n"), QStringLiteral("a note"), kEditInstant)}}));
             const QString second = held.uniqueKey(QStringLiteral("empty.bin"));
             out.push_back(std::make_unique<core::AddAttachmentCommand>(std::vector<core::DocumentAttachment>{
                 {first, core::newEmbeddedFile(first, QByteArray("one"), QString(), kEditInstant)},
                 {second, core::newEmbeddedFile(second, QByteArray(), QString(), kEditInstant)}}));
             return out;
         }},
        // Each file the document holds deleted alone, and all of them as one set.
        {"attachment.delete",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             if (page != 0 || !document.attachments().status() || document.attachments().size() == 0) return out;
             std::vector<QString> all;
             for (const core::DocumentAttachment& file : document.attachments().files()) {
                 out.push_back(std::make_unique<core::DeleteAttachmentCommand>(std::vector<QString>{file.key}));
                 all.push_back(file.key);
             }
             if (all.size() > 1) out.push_back(std::make_unique<core::DeleteAttachmentCommand>(std::move(all)));
             return out;
         }},
        // Stage 6 T13 (D6-20): an IMPORT that only adds -- a highlight and a note with its pop-up under names the
        // document does not hold, referring to each other by name, as an exchange brings them -- and one PLANNED BY
        // THE MERGE, as the shell plans one: the page's own comments exported, brought back newer with new words,
        // and merged -- every one this build can write replaced in place, the rest refused and left out.
        {"annot.import",
         [](const core::Document& document, int page) {
             std::vector<std::unique_ptr<Command>> out;
             const core::AnnotationStore& store = document.annotations();
             if (!store.status()) return out;
             core::Annotation highlight = core::newAnnotation(core::AnnotationSubtype::Highlight, page, QStringLiteral("Import"), 1791504000);
             highlight.nm = QStringLiteral("5043e2eb-3e13-d3bf-03ab-reversible") + QString::number(page);
             highlight.id = core::AnnotationId::ofCreated(highlight.nm);
             highlight.quadPoints = {36, 60, 136, 60, 36, 48, 136, 48};
             highlight.rect = *core::boundsOfPoints(highlight.quadPoints);
             core::Annotation note = core::newAnnotation(core::AnnotationSubtype::Text, page, QStringLiteral("Import"), 1791504000);
             note.nm = QStringLiteral("imported-note-") + QString::number(page);
             note.id = core::AnnotationId::ofCreated(note.nm);
             note.icon = QStringLiteral("Comment");
             note.rect = core::PdfRect{core::PdfPoint{300, 300}, core::PdfSize{20, 20}};
             note.contents = QStringLiteral("Imported (Zoë)");
             core::Annotation popup;
             popup.subtype = core::AnnotationSubtype::Popup;
             popup.page = page;
             popup.nm = core::popupNameFor(note.nm);
             popup.id = core::AnnotationId::ofCreated(popup.nm);
             popup.rect = core::PdfRect{core::PdfPoint{320, 200}, core::PdfSize{180, 100}};
             popup.parent = note.id;
             popup.open = false;
             note.popup = popup.id;
             out.push_back(std::make_unique<core::ImportAnnotationsCommand>(std::vector<core::Annotation>{highlight, note, popup},
                                                                            std::vector<core::Annotation>{}));

             std::vector<std::size_t> owned;
             for (const std::size_t index : store.onPage(page)) {
                 if (store.isTopLevel(index)) owned.push_back(index);
             }
             core::Fdf exchange = store.exportFdf(owned);
             for (core::Annotation& a : exchange.annotations) {
                 if (a.subtype == core::AnnotationSubtype::Popup) continue;
                 a.contents += QStringLiteral(" (imported)");
                 a.modified = core::PdfDate::fromUtcSeconds(kEditInstant);
             }
             const core::FdfImport plan = store.importFdf(
                 exchange, core::importCheck(document, [](const core::Annotation& a) { return pdf::ops::MutationSinkImpl::canCreate(a); }));
             if (!plan.changesNothing())
                 out.push_back(std::make_unique<core::ImportAnnotationsCommand>(plan.added, plan.replaced));
             return out;
         }},
    };
    return table;
}

std::vector<std::string> missingGenerators(const Generators& generators)
{
    std::vector<std::string> missing;
    for (const QLatin1String typeId : core::CommandRegistry::typeIds()) {
        std::string id(typeId.data(), static_cast<std::size_t>(typeId.size()));
        if (generators.find(id) == generators.end())
            missing.push_back(std::move(id));
    }
    return missing;
}

// Every corpus file the product may edit, as far as a headless suite can tell: every PDF outside
// encrypted/ (refused by the pre-flight, D3-7), minus the file its two readers count differently.
std::vector<fs::path> corpusFiles()
{
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf")
            continue;
        const fs::path relative = fs::relative(entry.path(), RAWPAGE_CORPUS_DIR);
        if (relative.begin()->string() == "encrypted")
            continue;
        if (relative.generic_string() == "malformed/pages-loop.pdf")
            continue;
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

struct Report {
    std::size_t files = 0;            // editable: opened with a sink
    std::vector<std::string> notEditable;   // the first-party writer could not open them, or refused them
    std::size_t combinations = 0;
    std::vector<std::string> failures;
};

Report runReversibility(const Generators& generators, const std::vector<fs::path>& files)
{
    Report report;
    for (const fs::path& path : files) {
        const std::string label = fs::relative(path, RAWPAGE_CORPUS_DIR).generic_string();
        tests::CosBackend backend;
        auto handle = backend.open(QString::fromStdString(path.string()), nullptr);
        pdf::ops::MutationSinkImpl* sink = handle ? backend.sinkFor(handle.value()) : nullptr;
        if (!sink) {
            report.notEditable.push_back(label);
            continue;
        }
        core::Document document;
        if (!document.hydrate(backend, handle.value()) || document.pages().count() == 0) {
            report.failures.push_back(label + ": opened with a sink but did not hydrate");
            continue;
        }
        ++report.files;

        const auto emptyDelta = [&]() -> std::optional<bool> {
            auto delta = sink->delta();
            if (!delta)
                return std::nullopt;
            return delta.value().isEmpty();
        };

        std::vector<int> pages{0};
        if (document.pages().count() > 1)
            pages.push_back(document.pages().count() - 1);

        // A failed revert leaves the document different from the file, so every later combination on
        // it would inherit the failure: the rest of the file is abandoned, by returning.
        const auto runFile = [&]() {
            for (const auto& [typeId, generate] : generators) {
                for (int page : pages) {
                    for (auto& command : generate(document, page)) {
                        ++report.combinations;
                        std::ostringstream where;
                        where << typeId << " on " << label << " page " << page << " "
                              << QJsonDocument(command->serialize()).toJson(QJsonDocument::Compact).toStdString()
                              << ": ";
                        const QByteArray before = document.modelHash();
                        if (emptyDelta() != true) {
                            report.failures.push_back(where.str() + "the sink was not clean before apply");
                            continue;
                        }
                        if (!command->apply(document, *sink)) {
                            report.failures.push_back(where.str() + "apply returned false");
                            continue;
                        }
                        if (document.modelHash() == before && emptyDelta() == true) {
                            report.failures.push_back(where.str() + "apply changed neither the model nor the sink");
                            continue;
                        }
                        if (!command->revert(document, *sink)) {
                            report.failures.push_back(where.str() + "revert returned false");
                            return;
                        }
                        const bool modelRestored = document.modelHash() == before;
                        const std::optional<bool> sinkClean = emptyDelta();
                        if (!modelRestored)
                            report.failures.push_back(where.str() + "revert did not restore the model hash");
                        if (!sinkClean.has_value())
                            report.failures.push_back(where.str() + "the sink could not compute its delta");
                        else if (!*sinkClean)
                            report.failures.push_back(where.str() + "revert left the sink with a non-empty delta");
                        if (!modelRestored || sinkClean != true)
                            return;
                    }
                }
            }
        };
        runFile();
    }
    return report;
}

// ---- A-44's planted liars -----------------------------------------------------------------------

// Applies a real rotation; its revert says it succeeded and restores NOTHING.
class LyingRotateCommand final : public Command {
public:
    explicit LyingRotateCommand(int page) : real_(page, 90) {}
    QLatin1String typeId() const override { return QLatin1String("test.lyingRotate"); }
    core::CatalogText name() const override { return real_.name(); }
    core::Scope scope() const override { return real_.scope(); }
    core::Operation operation() const override { return real_.operation(); }
    bool apply(core::Document& document, core::MutationSink& sink) override { return real_.apply(document, sink); }
    bool revert(core::Document&, core::MutationSink&) override { return true; }
    QJsonObject serialize() const override { return real_.serialize(); }

private:
    RotatePageCommand real_;
};

// Restores the MODEL and forgets the SINK -- the half a model-hash-only harness cannot see.
class ModelOnlyRevertCommand final : public Command {
public:
    explicit ModelOnlyRevertCommand(int page) : page_(page), real_(page, 90) {}
    QLatin1String typeId() const override { return QLatin1String("test.modelOnlyRevert"); }
    core::CatalogText name() const override { return real_.name(); }
    core::Scope scope() const override { return real_.scope(); }
    core::Operation operation() const override { return real_.operation(); }
    bool apply(core::Document& document, core::MutationSink& sink) override
    {
        original_ = static_cast<int>(document.pages().rotation(page_));
        return real_.apply(document, sink);
    }
    bool revert(core::Document& document, core::MutationSink&) override
    {
        return document.pages().setRotation(page_, original_);
    }
    QJsonObject serialize() const override { return real_.serialize(); }

private:
    int page_;
    int original_ = 0;
    RotatePageCommand real_;
};

// Restores the SINK and forgets the MODEL.
class SinkOnlyRevertCommand final : public Command {
public:
    explicit SinkOnlyRevertCommand(int page) : page_(page), real_(page, 90) {}
    QLatin1String typeId() const override { return QLatin1String("test.sinkOnlyRevert"); }
    core::CatalogText name() const override { return real_.name(); }
    core::Scope scope() const override { return real_.scope(); }
    core::Operation operation() const override { return real_.operation(); }
    bool apply(core::Document& document, core::MutationSink& sink) override
    {
        original_ = static_cast<int>(document.pages().rotation(page_));
        return real_.apply(document, sink);
    }
    bool revert(core::Document&, core::MutationSink& sink) override
    {
        return static_cast<bool>(sink.setPageRotation(page_, original_));
    }
    QJsonObject serialize() const override { return real_.serialize(); }

private:
    int page_;
    int original_ = 0;
    RotatePageCommand real_;
};

// Does nothing either way -- passes "restores" trivially, and must fail "changed something".
class InertCommand final : public Command {
public:
    explicit InertCommand(int page) : page_(page) {}
    QLatin1String typeId() const override { return QLatin1String("test.inert"); }
    core::CatalogText name() const override { return {QLatin1String("command.page.rotate"), {}}; }
    core::Scope scope() const override { return core::Scope::page(page_); }
    core::Operation operation() const override { return core::Operation::EditPages; }
    bool apply(core::Document&, core::MutationSink&) override { return true; }
    bool revert(core::Document&, core::MutationSink&) override { return true; }
    QJsonObject serialize() const override { return {}; }

private:
    int page_;
};

template <typename Liar>
Generators liar(const char* typeId)
{
    return Generators{{typeId, [](const core::Document&, int page) {
                           std::vector<std::unique_ptr<Command>> out;
                           out.push_back(std::make_unique<Liar>(page));
                           return out;
                       }}};
}

// Every failure names the command, and at least one of them gives `reason`.
bool failuresName(const Report& report, const std::string& typeId, const std::string& reason)
{
    const bool allNamed = std::all_of(report.failures.begin(), report.failures.end(),
                                      [&](const std::string& failure) { return failure.rfind(typeId, 0) == 0; });
    const bool anyReason = std::any_of(report.failures.begin(), report.failures.end(),
                                       [&](const std::string& failure) { return failure.find(reason) != std::string::npos; });
    return allNamed && anyReason;
}

std::vector<fs::path> controlFiles()
{
    return {fs::path(RAWPAGE_CORPUS_DIR) / "ordinary" / "text-a4.pdf",
            fs::path(RAWPAGE_CORPUS_DIR) / "ordinary" / "rotate-inherited.pdf"};
}

} // namespace

// ==========================================================================================
// A-44 -- the harness can read a wrong answer. Declared FIRST: A-43 is trusted only after it.
// ==========================================================================================

TEST_CASE("reversibility harness fails a command whose revert lies", "[cmd][reversibility][control]")
{
    SECTION("revert returns true and restores nothing")
    {
        const Report report = runReversibility(liar<LyingRotateCommand>("test.lyingRotate"), controlFiles());
        INFO("failures: " << report.failures.size());
        REQUIRE_FALSE(report.failures.empty());
        CHECK(failuresName(report, "test.lyingRotate", "revert did not restore the model hash"));
        CHECK(report.files == 2);
    }
    SECTION("revert restores the model and forgets the sink")
    {
        const Report report = runReversibility(liar<ModelOnlyRevertCommand>("test.modelOnlyRevert"), controlFiles());
        REQUIRE_FALSE(report.failures.empty());
        CHECK(failuresName(report, "test.modelOnlyRevert", "non-empty delta"));
    }
    SECTION("revert restores the sink and forgets the model")
    {
        const Report report = runReversibility(liar<SinkOnlyRevertCommand>("test.sinkOnlyRevert"), controlFiles());
        REQUIRE_FALSE(report.failures.empty());
        CHECK(failuresName(report, "test.sinkOnlyRevert", "did not restore the model hash"));
    }
    SECTION("apply and revert both do nothing")
    {
        const Report report = runReversibility(liar<InertCommand>("test.inert"), controlFiles());
        REQUIRE_FALSE(report.failures.empty());
        CHECK(failuresName(report, "test.inert", "changed neither"));
    }
    SECTION("a registered type id with no generator")
    {
        CHECK(missingGenerators(Generators{}) == std::vector<std::string>{"page.rotate", "annot.add", "annot.delete", "annot.edit",
                                                                          "annot.move", "annot.setAppearance", "annot.lock",
                                                                          "annot.reply", "annot.setStatus", "annot.import",
                                                                          "attachment.add", "attachment.delete", "page.move",
                                                                          "page.delete", "page.duplicate", "page.insert",
                                                                          "page.replace", "page.crop", "page.resize",
                                                                          "page.renumber", "page.thumbnails",
                                                                          "bookmark.create", "bookmark.edit", "bookmark.delete",
                                                                          "bookmark.reparent", "bookmark.setTarget",
                                                                          "bookmark.generate", "destination.create",
                                                                          "destination.rename", "destination.delete",
                                                                          "headerFooter.apply", "headerFooter.remove",
                                                                          "bates.apply", "bates.remove", "watermark.apply",
                                                                          "watermark.remove", "layer.create", "layer.delete",
                                                                          "layer.merge", "layer.setProperties", "tag.retype",
                                                                          "tag.move", "tag.setLanguage", "metadata.edit",
                                                                          "content.flatten", "form.setValues",
                                                                          "form.setOpenAction"});
    }
}

// ==========================================================================================
// A-43 -- reversibility over the corpus
// ==========================================================================================

TEST_CASE("reversibility of every registered command over every editable corpus file", "[cmd][reversibility][revert:RotatePageCommand][revert:AddAnnotationCommand][revert:DeleteAnnotationCommand][revert:EditAnnotationCommand][revert:MoveAnnotationCommand][revert:SetAnnotationAppearanceCommand][revert:LockAnnotationCommand][revert:ReplyToAnnotationCommand][revert:SetAnnotationStatusCommand][revert:AddAttachmentCommand][revert:DeleteAttachmentCommand][revert:ImportAnnotationsCommand][revert:MovePagesCommand][revert:DeletePagesCommand][revert:DuplicatePagesCommand][revert:InsertPagesCommand][revert:ReplacePagesCommand][revert:CropPagesCommand][revert:ResizePagesCommand][revert:RenumberPagesCommand][revert:SetEmbeddedThumbnailsCommand][revert:CreateBookmarkCommand][revert:EditBookmarkCommand][revert:DeleteBookmarkCommand][revert:ReparentBookmarkCommand][revert:SetBookmarkTargetCommand][revert:GenerateBookmarksCommand][revert:CreateDestinationCommand][revert:RenameDestinationCommand][revert:DeleteDestinationCommand][revert:ApplyHeaderFooterCommand][revert:RemoveHeaderFooterCommand][revert:ApplyBatesCommand][revert:RemoveBatesCommand][revert:ApplyWatermarkCommand][revert:RemoveWatermarkCommand][revert:CreateLayerCommand][revert:DeleteLayerCommand][revert:MergeLayersCommand][revert:SetLayerPropertiesCommand][revert:RetagElementCommand][revert:MoveStructureElementCommand][revert:SetStructureLanguageCommand][revert:EditMetadataCommand][revert:FlattenContentCommand][revert:SetFieldValuesCommand][revert:SetFormOpenActionCommand]")
{
    const std::vector<std::string> missing = missingGenerators(registeredGenerators());
    INFO("registered type ids with no generator: " << missing.size());
    CHECK(missing.empty());
    REQUIRE(pageThree().has_value());   // Stage 7 T13: the page stamp is in `annot.add`'s set, not silently left out

    const std::vector<fs::path> files = corpusFiles();
    const Report report = runReversibility(registeredGenerators(), files);

    std::cout << "reversibility: " << report.combinations << " combinations over " << report.files
              << " editable corpus files; " << report.failures.size() << " failures; "
              << report.notEditable.size() << " of " << files.size()
              << " files the first-party writer did not open for editing:";
    for (const std::string& label : report.notEditable)
        std::cout << " " << label;
    std::cout << "\n";
    for (const std::string& failure : report.failures)
        UNSCOPED_INFO(failure);
    CHECK(report.failures.empty());

    // Every ordinary and signed file is editable (tst_backendedit's control), so a harness that
    // skipped most of the corpus would show here rather than as a quietly short run.
    CHECK(report.files >= 36);
    CHECK(report.combinations >= report.files * 3);
}

// ==========================================================================================
// Stage 8 guide A-116 (I-05) -- the same commands, a save that rewrites between the command and its undo
//
// The undo after a Save As names objects the rewrite DROPPED (Stage 7 D7-29). A-43 never saves and Stage 7's A-124 undoes
// three commands, so a command that looked its object up only in the new file was refused and nothing said so. Over the
// FEW files that between them give every command something to do; run once over every sound corpus file under 60 KB on
// 2026-12-04 (8,039 combinations, 222 s) with the two exceptions below and no other.
// ==========================================================================================

namespace {

// What a fresh open of the file at `path` reads as.
QByteArray hashOnDisk(const QString& path)
{
    tests::CosBackend backend;
    auto handle = backend.open(path, nullptr);
    if (!handle) return {};
    core::Document document;
    if (!document.hydrate(backend, handle.value())) return {};
    return document.modelHash();
}

} // namespace

TEST_CASE("every registered command is undone and done again after a Save As that rewrote the file", "[cmd][reversibility][S8-I-05][A-116]")
{
    int combinations = 0;
    std::map<std::string, int> ran;
    std::vector<std::string> failures;
    for (const std::string relative : {"ordinary/annots-mixed.pdf", "ordinary/annots-direct.pdf", "ordinary/dests-named.pdf",
                                       "assembly/refs-every-kind.pdf", "assembly/layers.pdf", "assembly/tagged-headings.pdf",
                                       "ordinary/attachments.pdf", "forms/every-type.pdf"}) {
        for (const auto& [typeId, generate] : registeredGenerators()) {
            for (const bool last : {false, true}) {
                for (std::size_t sample = 0;; ++sample) {
                    auto session = tests::openCopy(relative);
                    if (!session) break;
                    core::CommandJournal& journal = *session->journal;
                    const int page = last ? journal.document().pages().count() - 1 : 0;
                    if (last && page == 0) break;
                    auto commands = generate(journal.document(), page);
                    if (sample >= commands.size()) break;
                    const std::string label = typeId + " #" + std::to_string(sample) + " on " + relative + " page " + std::to_string(page);
                    const auto failed = [&failures, &label](const std::string& what) { failures.push_back(label + ": " + what); };
                    const QByteArray before = journal.document().modelHash();
                    const core::Status applied = journal.run(std::move(commands[sample]));
                    if (!applied) continue;
                    ++combinations;
                    ++ran[typeId];
                    const QByteArray after = journal.document().modelHash();
                    const QString target = session->directory.filePath(QStringLiteral("whole.pdf"));
                    const auto why = [](const auto& result) {
                        return std::string(result.error().messageKey.data()) + " " + result.error().context.toStdString();
                    };
                    if (const auto saved = session->coordinator->saveAs(journal, target); !saved) { failed("not saved whole: " + why(saved)); continue; }
                    if (!journal.undo()) { failed("the undo refused"); continue; }
                    if (journal.document().modelHash() != before) failed("undone: not the model it was");
                    if (const auto saved = session->coordinator->save(journal, target); !saved) { failed("undone: not saved: " + why(saved)); continue; }
                    // Two differences are not losses: a comment written inline is an object of its own once it was edited (D6-4),
                    // and a destination put back into a PDF 1.1 `/Dests` dictionary, which has no order, is its last key.
                    const bool renamed = (relative == "ordinary/annots-direct.pdf" && typeId.rfind("annot.", 0) == 0)
                                         || (relative == "ordinary/dests-named.pdf" && typeId == "page.delete");
                    if (!renamed && hashOnDisk(target) != hashOnDisk(session->path)) failed("undone: the file does not read as the original");
                    if (!journal.redo()) { failed("the redo refused"); continue; }
                    if (journal.document().modelHash() != after) failed("done again: not the model it was");
                    if (const auto saved = session->coordinator->save(journal, target); !saved) failed("done again: not saved: " + why(saved));
                }
            }
        }
    }
    std::cout << "A-116: " << combinations << " combinations of " << ran.size() << " commands\n";
    for (const std::string& failure : failures) UNSCOPED_INFO(failure);
    CHECK(failures.empty());
    for (const auto& [typeId, generate] : registeredGenerators()) {
        INFO(typeId << " had nothing to do in any of the files");
        CHECK(ran.count(typeId) == 1);
    }
}
