// pdf/ops/TypedTextWriter -- THE ONE EMITTER of laid-out typed text (`core::layoutTypedText`'s runs) into a content
// stream and its resources. Stage 8c T5 (`Stage8c-Scripts-Plan.md` §6, D8c-5, D8c-6); guide A-18.
//
// Every writer that draws text RawPage lays out goes through it: a free text's, a dynamic stamp's and a redaction
// overlay's appearance (`AppearanceStreamBuilder`), a header, footer, Bates or text watermark (`DecorationOps`), an
// imposed sheet's label (`ImpositionOps`), a report sheet's texts -- the comments summary and the comparison report --
// (`ReportBuilder`) and the table-of-contents page (`ObjectGraphCopier`). One place, so the next stage's change to how a
// run is shown -- an embedded face, `/ActualText` (T6, T7) -- is made once.
//
// T5 CHANGED NO BYTE. Before it the eight writers spelled the same operators three ways, and A-18 holds each to the
// bytes it wrote before: so the variants are KEPT, as options, rather than unified --
//   * the FONTS in the order they were written (`Order`): first use, with a name given first kept first (an appearance:
//     its `/DA` face, a stamp's title face), or by face (every writer that collected them in a `std::set`). The order is
//     the order the font objects are numbered in.
//   * the RUNS, inside one `BT` at the current text matrix (`runs`): `Tf` when the face changes, and a run that encodes
//     to nothing refused or passed over (`Empty`). Three writers set `Tf` before EVERY run; that is the same bytes, since
//     `layoutTypedText` starts a run only where the face changes (`core/doc/TypedText.cpp`) -- so they pass a face fresh
//     for each line, and no option says it (a plant writing `Tf` only on a change moved none of A-18's fixtures);
//   * or the RUNS PLACED (`placed`): each in its own `BT ... ET` from a point, the next where the last one's width ends,
//     its numbers spelled by the writer's own formatter (`Number`) -- five decimals in imposition and reports, two on
//     the contents page.
// Unifying them would move bytes in files the earlier stages' cases and goldens hold; it is not this task's.
//
// T6: AN EMBEDDED RUN (`core::TypedRun::embedded`, a layout asked for `core::TypedFaces::Embedded`). `use(layout)` makes
// each family's `EmbeddedFont` and SHOWS every embedded run there and then -- the font's subset is the glyphs shown, and
// the font objects are written (`fonts`) before the content is, as every writer here has always ordered it -- keeping
// the operators until `line` draws the run: `Tf` with the face's resource (`core::embeddedFontResource`), then them. A
// line displayed out of its logical order (`lineDisplayedOutOfOrder`) is wrapped WHOLE in `/ActualText`, its runs then
// not (D8c-5 (a)). Each writer's fonts are its own (D8c-6): the object key holds a digest of the glyphs and the text
// they carry, so two appearances in one save share a subset only when it is the same subset. The static `placed` and
// `runs` take Stage 6's faces only and treat an embedded run as one that encodes to nothing.
//
// T7, T8: ONE WRITER PER OPERATION (D8c-6). A header's, a Bates run's, a report's, an imposition's or a contents page's
// writer is `use`d with EVERY line the operation draws -- every page's -- before its fonts are written, so each face is
// one object, its subset every glyph the operation shows. `use(line, size)` takes one laid-out line (a decoration keeps
// its lines, not its layouts); the member `placed` draws a line run by run, an embedded run's own `BT ... ET` holding its
// shown operators, and a line out of its logical order inside one `/ActualText` span round them all.

#ifndef RAWPAGE_PDF_OPS_TYPEDTEXTWRITER_H
#define RAWPAGE_PDF_OPS_TYPEDTEXTWRITER_H

#include "core/Result.h"
#include "core/doc/TypedText.h"
#include "pdf/cos/CosObject.h"
#include "pdf/ops/EmbeddedFontWriter.h"

#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace rawpage::pdf::cos {
class ContentStreamBuilder;
}

namespace rawpage::pdf::ops {

class AppearanceObjects;

class TypedTextWriter {
public:
    // How the fonts are ordered when written -- the order their objects are numbered in.
    enum class Order {
        FirstUse,   // as named and used, each resource once
        ByFace,     // by `core::TypedFont`, each face once
    };
    explicit TypedTextWriter(Order order = Order::FirstUse) : order_(order) {}

    // THE FONTS. A resource already written, under its own name (a stamp's title face).
    void name(const std::string& resource, cos::CosRef at);
    // `face` under `resource` -- a free text's `/DA` name, which may differ from the face's own (`Helvetica`, `Helv`).
    void use(core::TypedFont face, const std::string& resource);
    // `face` under its own resource name.
    void use(core::TypedFont face);
    void use(const std::vector<core::TypedRun>& runs);
    // Every face `layout` uses -- an embedded run's shown now (see the header). `error.font.noFace` when a face the
    // layout chose cannot be had or embedded any more.
    core::Status use(const core::TypedLayout& layout);
    // ... and one line of a layout made at `size` (T7).
    core::Status use(const core::TypedLine& line, double size);
    // Whether anything is to be written.
    bool empty() const noexcept { return uses_.empty(); }
    // Each font written through `objects` -- shared by key, so two writers asking for one face get one object -- in
    // this writer's order: the entries of a `/Font` resource dictionary. An embedded font that cannot be written is
    // left out and its error kept (`error`).
    std::vector<cos::CosObject::Entry> fonts(AppearanceObjects& objects) const;
    const std::optional<core::Error>& error() const noexcept { return error_; }

    // ONE LINE of `use`d layout inside `BT`, from the current text position: each run in its face at `size` -- `Tf`
    // when the resource differs from `resource`, which the call updates -- the line wrapped in `/ActualText` when it is
    // displayed out of its logical order. `false` as `runs` gives it.

    // THE RUNS inside one `BT`, from the current text position, each in its face at `size`: `Tf` only when the face
    // differs from `face`, which the call updates -- a line that must set its face passes it empty.
    enum class Empty {
        Refuse,     // a run that encodes to nothing stops the call: `false`
        Skip,       // ... is passed over, its `Tf` written
    };
    bool line(cos::ContentStreamBuilder& content, const core::TypedLine& line, double size, Empty empty,
              std::string& resource) const;
    // Stage 6's faces only (see the header).
    static bool runs(cos::ContentStreamBuilder& content, const std::vector<core::TypedRun>& runs, double size, Empty empty,
                     std::optional<core::TypedFont>& face);

    // THE RUNS PLACED: each `BT /<face> <size> Tf <fill><x> <y> Td <codes> Tj ET`, from (`x`, `y`), the next run where
    // this one's width ends; a run that encodes to nothing is passed over, its width kept. `fill` is written as given
    // (`"0 0 1 rg "`), `number` spells every number.
    using Number = std::string (*)(double);
    static void placed(std::string& content, const std::vector<core::TypedRun>& runs, double x, double y, double size,
                       Number number, const std::string& fill = std::string());
    // ... a `use`d line, embedded runs drawn (T7, T8). A line of Stage 6's faces only is the static call's bytes.
    void placed(std::string& content, const core::TypedLine& line, double x, double y, double size, Number number,
                const std::string& fill = std::string()) const;

private:
    struct Use {
        std::string resource;
        std::optional<core::TypedFont> face;   // absent: `at` names an object already written, or `family` an embedded face
        cos::CosRef at;
        QString family;                        // an embedded face's
    };
    using RunKey = std::tuple<const void*, int, int>;   // the shaped paragraph, the line, the run
    Order order_;
    std::vector<Use> uses_;
    std::map<QString, EmbeddedFont> embedded_;
    std::map<RunKey, std::string> shown_;
    mutable std::optional<core::Error> error_;
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_TYPEDTEXTWRITER_H
