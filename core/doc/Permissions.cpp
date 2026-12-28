// core/doc/Permissions -- implementation. Stage 3 T4. See the header for what is refused and why.

#include "core/doc/Permissions.h"

#include "core/doc/PageMap.h"
#include "core/doc/PageTree.h"
#include "core/export/ImageExport.h"

#include <algorithm>
#include <cmath>

namespace rawpage::core {

Permissions Permissions::refused(const char* key, QString context)
{
    Permissions permissions;
    permissions.editable_ = false;
    permissions.refusalKey_ = QLatin1String(key);
    permissions.refusalContext_ = std::move(context);
    return permissions;
}

Permissions Permissions::assess(const PageTree& engine, CosReading reading,
                                const std::vector<CosPageFacts>& cos)
{
    if (reading == CosReading::Encrypted)
        return refused("error.edit.encrypted");
    if (reading == CosReading::NoPageMap)
        return refused("error.edit.noPageMap");

    if (static_cast<std::size_t>(engine.count()) != cos.size()) {
        return refused("error.edit.pageCountDisagrees",
                       QStringLiteral("%1/%2").arg(engine.count()).arg(cos.size()));
    }

    for (int index = 0; index < engine.count(); ++index) {
        const CosPageFacts& ours = cos[static_cast<std::size_t>(index)];
        const Page* theirs = engine.at(index);
        // Context is the 1-based page number a person would look for, untranslated (core/Result.h).
        const QString page = QString::number(index + 1);

        if (static_cast<int>(theirs->rotation()) != ours.rotation)
            return refused("error.edit.pageRotationDisagrees", page);

        // A first-party reading with no /MediaBox anywhere cannot be compared on size -- the engine
        // substitutes a default the file never stated -- so only a stated size is held to agree.
        // What is compared is the DRAWN box, the media box intersected with the crop box (see
        // `CosPageFacts`, Stage 7 guide I-01).
        if (ours.drawnSize) {
            const PdfSize engineSize = intersect(theirs->mediaBox(), theirs->cropBox()).size;
            if (std::fabs(std::fabs(ours.drawnSize->width) - std::fabs(engineSize.width)) > kSizeTolerance
                || std::fabs(std::fabs(ours.drawnSize->height) - std::fabs(engineSize.height))
                       > kSizeTolerance) {
                return refused("error.edit.pageSizeDisagrees", page);
            }
        }
    }

    Permissions permissions;
    permissions.editable_ = true;
    permissions.refusalKey_ = QLatin1String("");
    return permissions;
}

Status Permissions::may(Operation operation) const
{
    switch (operation) {
    case Operation::EditPages:
    case Operation::Annotate:
    case Operation::Attach:
    case Operation::EditOutline:
    case Operation::EditLayers:
    case Operation::EditTags:
    case Operation::EditMetadata:   // S8 T5 (D8-8)
    case Operation::FillForm:       // S9 T5 (D9-1)
        if (editable_)
            return Status{};
        return Error{ErrorCode::PermissionDenied, refusalKey_, refusalContext_};
    }
    return Error{ErrorCode::PermissionDenied, refusalKey_, refusalContext_};
}

namespace {

bool closeEnough(double a, double b)
{
    const double allowed = std::max(Permissions::kRectTolerance,
                                    Permissions::kRectRelativeTolerance * std::max(std::fabs(a), std::fabs(b)));
    return std::fabs(a - b) <= allowed;   // false for NaN, which is the answer wanted
}

bool sameEntry(const AnnotationFact& engine, const AnnotationFact& cos)
{
    if (engine.dictionary != cos.dictionary) return false;
    if (!engine.dictionary) return true;
    if (engine.subtype != cos.subtype) return false;
    if (engine.rect.has_value() != cos.rect.has_value()) return false;
    if (!engine.rect) return true;
    const PdfRect& a = *engine.rect;
    const PdfRect& b = *cos.rect;
    return closeEnough(a.left(), b.left()) && closeEnough(a.bottom(), b.bottom())
           && closeEnough(a.right(), b.right()) && closeEnough(a.top(), b.top());
}

} // namespace

void Permissions::assessAnnotations(const std::vector<std::vector<AnnotationFact>>& engine,
                                    const std::vector<std::vector<AnnotationFact>>& cos)
{
    disagreeing_.clear();
    const std::size_t pages = std::max(engine.size(), cos.size());
    static const std::vector<AnnotationFact> none;
    for (std::size_t page = 0; page < pages; ++page) {
        const std::vector<AnnotationFact>& theirs = page < engine.size() ? engine[page] : none;
        const std::vector<AnnotationFact>& ours = page < cos.size() ? cos[page] : none;
        bool same = theirs.size() == ours.size();
        for (std::size_t entry = 0; same && entry < theirs.size(); ++entry)
            same = sameEntry(theirs[entry], ours[entry]);
        if (!same) disagreeing_.push_back(static_cast<int>(page));
    }
}

Status Permissions::mayRestructurePages() const
{
    if (Status document = may(Operation::EditPages); !document) return document;
    if (treeDamage_)
        return Error{ErrorCode::Unsupported, QLatin1String("error.pdf.pageTreeDamaged"), QString::number(*treeDamage_)};
    return Status{};
}

Status Permissions::mayExport() const
{
    if (rights_.copy) return Status{};
    return Error{ErrorCode::PermissionDenied, QLatin1String("error.export.copyForbidden"), QString()};
}

Status Permissions::mayPrint() const
{
    if (rights_.print) return Status{};
    return Error{ErrorCode::PermissionDenied, QLatin1String("error.print.forbidden"), QString()};
}

int Permissions::printDpiCap() const noexcept
{
    return rights_.printHighQuality ? kMaxExportDpi : kLowQualityDpi;
}

bool Permissions::readingsDisagree() const noexcept
{
    const QLatin1String key = refusalKey_;
    return key == QLatin1String("error.edit.pageCountDisagrees") || key == QLatin1String("error.edit.pageRotationDisagrees")
           || key == QLatin1String("error.edit.pageSizeDisagrees") || !disagreeing_.empty();
}

Status Permissions::mayEditPage(int page) const
{
    if (Status document = may(Operation::EditPages); !document) return document;
    if (std::find(disagreeing_.begin(), disagreeing_.end(), page) != disagreeing_.end()) {
        return Error{ErrorCode::PermissionDenied, QLatin1String("error.edit.pageReadingsDisagree"),
                     QString::number(page + 1)};
    }
    return Status{};
}

void Permissions::applyPageMap(const PageMap& map)
{
    std::vector<int> moved;
    for (const int page : disagreeing_) {
        const int now = map.newIndexOf(page);
        if (now != PageMap::kNone) moved.push_back(now);
    }
    std::sort(moved.begin(), moved.end());
    moved.erase(std::unique(moved.begin(), moved.end()), moved.end());
    disagreeing_ = std::move(moved);
}

Status Permissions::mayAnnotate(int page) const
{
    if (Status document = may(Operation::Annotate); !document) return document;
    if (std::find(disagreeing_.begin(), disagreeing_.end(), page) != disagreeing_.end()) {
        // Context is the 1-based page number a person would look for, as for the page-tree refusals.
        return Error{ErrorCode::PermissionDenied, QLatin1String("error.edit.annotationsDisagree"),
                     QString::number(page + 1)};
    }
    return Status{};
}

} // namespace rawpage::core
