#include "pdf/render/PdfiumTextExtractor.h"

#include "core/text/PageTextModel.h"
#include "pdf/render/PdfiumDocument.h"
#include "pdf/render/PdfiumInit.h"

#include <fpdf_edit.h>
#include <fpdf_text.h>
#include <fpdfview.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rawpage::pdf::render {
namespace {

core::Error extractError(core::ErrorCode code, const char* key, int pageIndex)
{
    return core::Error{code, QLatin1String(key), QString::number(pageIndex)};
}

bool isHighSurrogate(unsigned int unit) noexcept { return unit >= 0xD800 && unit <= 0xDBFF; }
bool isLowSurrogate(unsigned int unit) noexcept { return unit >= 0xDC00 && unit <= 0xDFFF; }

core::PdfRect rectFrom(double left, double bottom, double right, double top)
{
    // Normalized rather than trusted, for `PdfiumDocument.cpp`'s reason: an inverted box is a
    // negative size, and a negative size multiplied through a scale is a highlight nobody sees.
    const double x0 = std::min(left, right);
    const double x1 = std::max(left, right);
    const double y0 = std::min(bottom, top);
    const double y1 = std::max(bottom, top);
    return core::PdfRect{core::PdfPoint{x0, y0}, core::PdfSize{x1 - x0, y1 - y0}};
}

core::PdfRect unite(const core::PdfRect& a, const core::PdfRect& b)
{
    return rectFrom(std::min(a.left(), b.left()), std::min(a.bottom(), b.bottom()),
                    std::max(a.right(), b.right()), std::max(a.top(), b.top()));
}

// The font that drew character `index`, as the engine names it. UTF-8 per `fpdf_text.h`, in the
// two-call shape: ask for the length (which includes the terminator), allocate, ask again.
core::text::FontIdentity fontIdentity(FPDF_TEXTPAGE page, int index)
{
    core::text::FontIdentity font;
    int flags = 0;
    const unsigned long length = FPDFText_GetFontInfo(page, index, nullptr, 0, &flags);
    if (length > 1) {
        std::vector<char> buffer(length);
        if (FPDFText_GetFontInfo(page, index, buffer.data(), length, &flags) == length)
            font.name = QString::fromUtf8(buffer.data(), static_cast<qsizetype>(length - 1));
    }
    font.flags = flags;
    // ZERO MEANS "COULD NOT SAY", measured at Stage 5 T2: the engine derives a weight from the
    // descriptor's /StemV, so a base-14 font with no descriptor -- `Helvetica-Bold` in every corpus
    // file -- reports 0, not 700. The model's "unknown" is -1, and `FontIdentity::isBold()` falls
    // back to the flags and the standard name for exactly this case.
    const int weight = FPDFText_GetFontWeight(page, index);
    font.weight = weight > 0 ? weight : -1;
    return font;
}

// Stage 8 guide I-61: `object` as an axis-aligned rectangle in page space -- one subpath of straight lines whose every
// point is a corner of its bounds (a `re`, or four `l`s). Anything else -- a curve, a second subpath, a turned box -- is
// not one.
bool rectangleOf(FPDF_PAGEOBJECT object, core::PdfRect& out)
{
    const int segments = FPDFPath_CountSegments(object);
    if (segments < 4 || segments > 6) return false;
    FS_MATRIX m{1, 0, 0, 1, 0, 0};
    if (!FPDFPageObj_GetMatrix(object, &m)) return false;
    std::vector<std::pair<double, double>> points;
    for (int s = 0; s < segments; ++s) {
        FPDF_PATHSEGMENT segment = FPDFPath_GetPathSegment(object, s);
        if (segment == nullptr) return false;
        const int type = FPDFPathSegment_GetType(segment);
        if ((s == 0) != (type == FPDF_SEGMENT_MOVETO) || type == FPDF_SEGMENT_BEZIERTO) return false;
        float x = 0.0F, y = 0.0F;
        if (!FPDFPathSegment_GetPoint(segment, &x, &y)) return false;
        points.emplace_back(m.a * x + m.c * y + m.e, m.b * x + m.d * y + m.f);
    }
    double x0 = points.front().first, x1 = x0, y0 = points.front().second, y1 = y0;
    for (const auto& [x, y] : points) {
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
        y0 = std::min(y0, y);
        y1 = std::max(y1, y);
    }
    for (const auto& [x, y] : points)
        if ((std::abs(x - x0) > 0.01 && std::abs(x - x1) > 0.01) || (std::abs(y - y0) > 0.01 && std::abs(y - y1) > 0.01))
            return false;
    out = rectFrom(x0, y0, x1, y1);
    return true;
}

// Stage 8 guide I-62: the paths a form object holds, at any depth -- bounded, as a hostile file can nest forms deep.
int pathsIn(FPDF_PAGEOBJECT form, int depth, int& budget)
{
    if (depth > 8) return 0;
    int paths = 0;
    const int count = FPDFFormObj_CountObjects(form);
    for (int i = 0; i < count && budget > 0; ++i, --budget) {
        FPDF_PAGEOBJECT inner = FPDFFormObj_GetObject(form, static_cast<unsigned long>(i));
        if (inner == nullptr) continue;
        const int type = FPDFPageObj_GetType(inner);
        if (type == FPDF_PAGEOBJ_PATH) ++paths;
        else if (type == FPDF_PAGEOBJ_FORM) paths += pathsIn(inner, depth + 1, budget);
    }
    return paths;
}

std::uint32_t argbOf(unsigned int r, unsigned int g, unsigned int b, unsigned int a)
{
    return ((a & 0xFFu) << 24) | ((r & 0xFFu) << 16) | ((g & 0xFFu) << 8) | (b & 0xFFu);
}

} // namespace

// THE PAGE'S CHARACTERS AND RULES, from a page the caller loaded and holds the engine lock over. Shared since Stage 8 T11
// with `PdfiumDocument::pagePicture`, which reads a conforming copy's flattened page the way search reads one.
bool PdfiumTextExtractor::readPage(void* enginePage, core::text::PageTextModel& model)
{
    auto* page = static_cast<FPDF_PAGE>(enginePage);
    FPDF_TEXTPAGE textPage = FPDFText_LoadPage(page);
    if (textPage == nullptr) return false;

    const int count = FPDFText_CountChars(textPage);
    if (count < 0) {
        FPDFText_ClosePage(textPage);
        return false;
    }

    // ONE FONT LOOKUP PER TEXT OBJECT, not per character. Every character of a text object is
    // drawn in that object's font, and `FPDFText_GetFontInfo` is a two-call string API -- on a
    // dense page that is 12,000 calls to learn two names. Keyed on the object pointer, which is
    // stable for the life of this text page and never leaves this function.
    std::unordered_map<const void*, int> fontOfObject;

    for (int index = 0; index < count; ++index) {
        unsigned int unit = FPDFText_GetUnicode(textPage, index);

        core::text::TextChar character;
        std::uint8_t flags = 0;
        if (FPDFText_IsGenerated(textPage, index) == 1)
            flags |= static_cast<std::uint8_t>(core::text::CharFlag::Generated);
        if (FPDFText_IsHyphen(textPage, index) == 1)
            flags |= static_cast<std::uint8_t>(core::text::CharFlag::Hyphen);
        if (FPDFText_HasUnicodeMapError(textPage, index) == 1)
            flags |= static_cast<std::uint8_t>(core::text::CharFlag::Unmapped);

        FS_RECTF loose{};
        if (FPDFText_GetLooseCharBox(textPage, index, &loose))
            character.box = rectFrom(loose.left, loose.bottom, loose.right, loose.top);
        double x = 0.0;
        double y = 0.0;
        if (FPDFText_GetCharOrigin(textPage, index, &x, &y)) character.origin = core::PdfPoint{x, y};
        const float angle = FPDFText_GetCharAngle(textPage, index);
        character.angle = angle < 0.0F ? 0.0 : static_cast<double>(angle);
        character.fontSize = FPDFText_GetFontSize(textPage, index);

        if (FPDF_PAGEOBJECT object = FPDFText_GetTextObject(textPage, index)) {
            const auto known = fontOfObject.find(object);
            if (known != fontOfObject.end()) {
                character.font = known->second;
            } else {
                character.font = model.addFont(fontIdentity(textPage, index));
                fontOfObject.emplace(object, character.font);
            }
            // Stage 8 guide I-63: a scan's OCR layer is text nobody is to see.
            if (FPDFTextObj_GetTextRenderMode(object) == FPDF_TEXTRENDERMODE_INVISIBLE)
                flags |= static_cast<std::uint8_t>(core::text::CharFlag::Invisible);
        }
        // Stage 8 guide I-56: its fill colour, kept as the engine says it.
        unsigned int red = 0, green = 0, blue = 0, alpha = 255;
        if (FPDFText_GetFillColor(textPage, index, &red, &green, &blue, &alpha)) character.fill = argbOf(red, green, blue, alpha);

        // ONE ENTRY PER UNICODE SCALAR (D5-2). The engine's unit is UTF-16 on this platform, so
        // a character above U+FFFF arrives as two entries; they are joined here, the boxes
        // united, and a surrogate with no partner is a broken mapping and flagged as one.
        if (isHighSurrogate(unit) && index + 1 < count
            && isLowSurrogate(FPDFText_GetUnicode(textPage, index + 1))) {
            const unsigned int low = FPDFText_GetUnicode(textPage, index + 1);
            FS_RECTF second{};
            if (FPDFText_GetLooseCharBox(textPage, index + 1, &second)) {
                character.box = unite(character.box, rectFrom(second.left, second.bottom,
                                                              second.right, second.top));
            }
            unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
            ++index;
        } else if (isHighSurrogate(unit) || isLowSurrogate(unit)) {
            flags |= static_cast<std::uint8_t>(core::text::CharFlag::Unmapped);
        }

        // A LINE-END HYPHEN ARRIVES AS U+0002, measured at Stage 5 T2 on `hyphenated.pdf`: the
        // engine flags the hyphen and REPLACES its codepoint with a control character that is
        // in no document. Stored as the hyphen-minus the content showed, because U+0002 in a
        // clipboard or a search string is text that is not there (the guide's new S1). The
        // bound: a line-end U+00AD or U+2010 in the content is recorded as U+002D too -- the
        // engine keeps no record of which it was.
        if (unit == 0x0002 && (flags & static_cast<std::uint8_t>(core::text::CharFlag::Hyphen)) != 0)
            unit = 0x002D;

        // ZERO is the engine's own "could not convert" (`fpdf_text.h`), and is unmapped by
        // definition whether or not the map-error flag says so.
        if (unit == 0) flags |= static_cast<std::uint8_t>(core::text::CharFlag::Unmapped);

        character.codepoint = static_cast<char32_t>(unit);
        character.flags = flags;
        model.append(character);
    }

    // THE PAGE'S RULING LINES (Stage 5 T4), for `LayoutAnalyzer`'s ruled tables: every top-level
    // path object that is thin in one direction. A bound on the count, because a hostile page can
    // carry a hundred thousand paths and a table detector needs a few dozen.
    constexpr int kMaxRules = 10000;
    const int objects = FPDFPage_CountObjects(page);

    // Stage 8 guide I-61, I-62: the page's filled rectangles and its drawings -- top-level objects only, each list bounded
    // by the model (`kMaxGraphics`).
    int budget = 200000;
    for (int i = 0; i < objects; ++i) {
        FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, i);
        if (object == nullptr) continue;
        const int type = FPDFPageObj_GetType(object);
        if (type == FPDF_PAGEOBJ_PATH) {
            int fill = 0;
            FPDF_BOOL stroke = 0;
            core::PdfRect box;
            unsigned int red = 0, green = 0, blue = 0, alpha = 255;
            if (FPDFPath_GetDrawMode(object, &fill, &stroke) && fill != FPDF_FILLMODE_NONE && rectangleOf(object, box)
                && FPDFPageObj_GetFillColor(object, &red, &green, &blue, &alpha))
                model.addFill(core::text::PageFill{box, argbOf(red, green, blue, alpha)});
        } else if (type == FPDF_PAGEOBJ_FORM && budget > 0) {
            float left = 0.0F, bottom = 0.0F, right = 0.0F, top = 0.0F;
            const int paths = pathsIn(object, 0, budget);
            if (paths > 0 && FPDFPageObj_GetBounds(object, &left, &bottom, &right, &top))
                model.addDrawing(core::text::PageDrawing{rectFrom(left, bottom, right, top), paths});
        }
    }

    int rules = 0;
    for (int i = 0; i < objects && rules < kMaxRules; ++i) {
        FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, i);
        if (object == nullptr || FPDFPageObj_GetType(object) != FPDF_PAGEOBJ_PATH) continue;
        // Stage 8 T14 (D8-26): A STROKED PATH OF MANY SUBPATHS -- a table whose every cell is one `re` in one path,
        // as `corpus/export/report.pdf` and `invoice.pdf` draw theirs -- is as many rules as it has straight edges
        // across or down; its bounds alone are the whole table, which is thin in no direction. A path of ONE subpath
        // is read by its bounds as before, so a page whose rules are each their own path reads as it did at Stage 5.
        const int segments = FPDFPath_CountSegments(object);
        int fill = 0;
        FPDF_BOOL stroke = 0;
        int subpaths = 0;
        for (int s = 0; s < segments; ++s)
            if (FPDFPathSegment_GetType(FPDFPath_GetPathSegment(object, s)) == FPDF_SEGMENT_MOVETO) ++subpaths;
        FS_MATRIX matrix{1, 0, 0, 1, 0, 0};
        if (subpaths > 1 && FPDFPath_GetDrawMode(object, &fill, &stroke) && stroke != 0 && FPDFPageObj_GetMatrix(object, &matrix)) {
            const auto place = [&matrix](float x, float y) {
                return std::pair<double, double>{matrix.a * x + matrix.c * y + matrix.e, matrix.b * x + matrix.d * y + matrix.f};
            };
            // Each straight edge across (y; x from, to) or down (x; y from, to) -- then those on one line that touch made
            // one, so two cells' shared side is one rule and a row's rule runs the table's width where no span breaks it.
            struct Edge {
                double at, from, to;
            };
            std::vector<Edge> across, down;
            std::pair<double, double> start{0, 0}, at{0, 0};
            const auto edge = [&](std::pair<double, double> a, std::pair<double, double> b) {
                if (std::abs(a.second - b.second) < 0.01)
                    across.push_back(Edge{a.second, std::min(a.first, b.first), std::max(a.first, b.first)});
                else if (std::abs(a.first - b.first) < 0.01)
                    down.push_back(Edge{a.first, std::min(a.second, b.second), std::max(a.second, b.second)});
            };
            for (int s = 0; s < segments; ++s) {
                FPDF_PATHSEGMENT segment = FPDFPath_GetPathSegment(object, s);
                float x = 0.0F, y = 0.0F;
                if (segment == nullptr || !FPDFPathSegment_GetPoint(segment, &x, &y)) continue;
                const std::pair<double, double> point = place(x, y);
                const int type = FPDFPathSegment_GetType(segment);
                if (type == FPDF_SEGMENT_MOVETO) {
                    start = at = point;
                    continue;
                }
                if (type == FPDF_SEGMENT_LINETO) edge(at, point);
                at = point;
                if (FPDFPathSegment_GetClose(segment)) {
                    edge(at, start);
                    at = start;
                }
            }
            const auto joined = [](std::vector<Edge> edges) {
                std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) {
                    return std::make_pair(a.at, a.from) < std::make_pair(b.at, b.from);
                });
                std::vector<Edge> out;
                for (const Edge& e : edges)
                    if (!out.empty() && std::abs(out.back().at - e.at) < 0.01 && e.from <= out.back().to + 0.01)
                        out.back().to = std::max(out.back().to, e.to);
                    else
                        out.push_back(e);
                return out;
            };
            for (const Edge& e : joined(std::move(across))) {
                if (rules >= kMaxRules) break;
                const std::size_t before = model.rules().size();
                model.addRule(rectFrom(e.from, e.at, e.to, e.at));
                if (model.rules().size() > before) ++rules;
            }
            for (const Edge& e : joined(std::move(down))) {
                if (rules >= kMaxRules) break;
                const std::size_t before = model.rules().size();
                model.addRule(rectFrom(e.at, e.from, e.at, e.to));
                if (model.rules().size() > before) ++rules;
            }
            continue;
        }
        float left = 0.0F, bottom = 0.0F, right = 0.0F, top = 0.0F;
        if (!FPDFPageObj_GetBounds(object, &left, &bottom, &right, &top)) continue;
        const std::size_t before = model.rules().size();
        model.addRule(rectFrom(left, bottom, right, top));
        if (model.rules().size() > before) ++rules;
    }

    FPDFText_ClosePage(textPage);
    return true;
}

PdfiumTextExtractor::PdfiumTextExtractor(PdfiumDocument& document, core::DocumentHandle self)
    : document_(document), self_(self)
{
}

core::Status PdfiumTextExtractor::extractPage(core::DocumentHandle document, int pageIndex,
                                              core::text::PageTextModel& into)
{
    if (document != self_) {
        return core::Error{core::ErrorCode::InvalidArgument,
                           QLatin1String("error.backend.unknownDocument"),
                           QString::number(static_cast<qulonglong>(document.id))};
    }
    // The TREE's page count, not the engine's: `PdfiumDocument` drops a trailing run of pages the
    // engine claims and cannot load (`pages-count-wrong.pdf`'s /Count 97 over three kids), and an
    // extractor that answered for page 50 of that file would be describing a page the viewer says
    // does not exist. Since S7 T3 it is the tree the ENGINE draws (`drawnPagesLocked`), checked under the
    // lock below, after the swap: a page command changes which pages there are.

    // BUILT ASIDE AND SWAPPED IN AT THE END, so a failure leaves `into` exactly as it was. Partial
    // application is a bug in this project (CLAUDE.md), and a half-filled model is a page that
    // appears to end in the middle of a sentence.
    core::text::PageTextModel model(pageIndex);

    document_.awaitShown();   // S7 T4: as the rasterizer -- a revision behind its verify, waited for with no lock held
    {
        // EVERYTHING inside the lock, as the rasterizer does -- the page load, the text page, every
        // query and both closes. PDFium's sharing is process-global (I-05), so a text query racing a
        // render on another document is the same heap corruption as two renders.
        const std::lock_guard<EngineMutex> guard(engineLock());

        auto* engine = static_cast<FPDF_DOCUMENT>(document_.engineHandle());
        if (engine == nullptr)
            return extractError(core::ErrorCode::Unavailable, "error.render.documentClosed", pageIndex);
        if (document_.drawnPagesLocked().at(pageIndex) == nullptr)
            return extractError(core::ErrorCode::InvalidArgument, "error.render.noSuchPage", pageIndex);

        FPDF_PAGE page = FPDF_LoadPage(engine, pageIndex);
        if (page == nullptr)
            return extractError(core::ErrorCode::ParseFailure, "error.text.extractFailed", pageIndex);
        const bool read = readPage(page, model);
        FPDF_ClosePage(page);
        if (!read) return extractError(core::ErrorCode::ParseFailure, "error.text.extractFailed", pageIndex);
    }

    into = std::move(model);
    return {};
}

} // namespace rawpage::pdf::render
