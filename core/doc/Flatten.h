// core/doc/Flatten -- what a flatten bakes, removes and leaves, decided on the model before anything changes. Stage 8 T6,
// decision D8-11 (`Stage8-SaveExport-Plan.md` §3.3).
//
// WHAT SHOWS IS WHAT IS BAKED. For each page of the set, each annotation its listing holds, in order:
//   * a LINK stays a link, and an entry that is no dictionary stays as it is;
//   * a POP-UP goes with the annotation it belongs to, and stays when that one stays;
//   * a WIDGET -- only when fields are asked for -- is baked from the appearance it has: a SIGNATURE field is never
//     flattened (left, counted); one with NO appearance is refused BY NAME -- left, its field's full name in the report
//     (`FlattenReport::fieldsWithoutAppearance`) -- and when the form's `/NeedAppearances` is true the whole flatten is
//     refused (`error.flatten.needAppearances`, the first field's name), nothing changed: Stage 9 builds appearances;
//   * every other annotation -- only when comments are asked for -- is SHOWN or not by the reading: `Hidden` never,
//     `NoView` not on screen, no `Print` not on paper, and one whose layer is off (`FlattenOptions::hiddenByLayer`, the
//     caller's view -- `IDocumentBackend::annotationsOffScreen`, guide I-01's rule) neither. Shown, with an appearance of
//     its own: BAKED -- drawn into the page and taken out. Shown with none: LEFT -- what a reader draws for it is the
//     reader's. Not shown: left, or taken out with nothing drawn when the person ticks *also remove hidden*;
//   * a REPLY to an annotation that goes goes with it (its `/IRT` chain), baked where it shows; the report counts every
//     reply whose words thereby leave the document.
// The plan is in listing order; a page with nothing baked gets no decoration.

#ifndef RAWPAGE_CORE_DOC_FLATTEN_H
#define RAWPAGE_CORE_DOC_FLATTEN_H

#include "core/Result.h"
#include "core/doc/Annotation.h"
#include "core/doc/HeaderFooter.h"

#include <QJsonObject>

#include <cstdint>
#include <utility>
#include <vector>

namespace rawpage::core {

class Document;

enum class FlattenReading : std::uint8_t { Screen, Print };

struct FlattenOptions {
    std::vector<int> pages;                   // a page set; empty: every page
    FlattenReading reading = FlattenReading::Screen;
    bool comments = true;
    bool fields = true;
    bool removeHidden = false;
    std::vector<AnnotationId> hiddenByLayer;  // the annotations the caller's view hides by their layer
    friend bool operator==(const FlattenOptions&, const FlattenOptions&) = default;

    QJsonObject toJson() const;
    static std::optional<FlattenOptions> fromJson(const QJsonObject& json);
};

// What a flatten did, said to the person.
struct FlattenReport {
    int baked = 0;              // annotations drawn into their pages, widgets among them
    int fields = 0;             // of them, widgets
    int removedHidden = 0;      // taken out with nothing drawn
    int popups = 0;             // pop-ups that went with their annotation
    int repliesLost = 0;        // replies whose words are no longer in the document
    int leftNoAppearance = 0;   // shown, but with no appearance of their own to bake
    int leftSignatures = 0;     // signature fields, never flattened
    int links = 0;              // links, left
    std::vector<QString> fieldsWithoutAppearance;   // refused by name: no appearance to bake (Stage 9 builds them)
    std::vector<int> pages;     // the pages anything was baked into or taken from
    friend bool operator==(const FlattenReport&, const FlattenReport&) = default;
};

struct FlattenPlan {
    // Every listing to take out, with the annotation it names, ascending by page and position.
    std::vector<std::pair<AnnotationPlacement, Annotation>> removed;
    // Per page that bakes anything: its decoration (`DecorationKind::Flatten`).
    std::vector<int> pages;
    std::vector<PageDecoration> decorations;
    FlattenReport report;
};

// The plan for `options` over `document`, or why not, by key -- `error.flatten.nothing` when nothing would change.
Result<FlattenPlan> planFlatten(const Document& document, const FlattenOptions& options);

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_FLATTEN_H
