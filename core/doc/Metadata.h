// core/doc/Metadata -- the document's metadata: its Info dictionary and its XMP packet, as one editable model.
// Stage 4 T4 read the Info dictionary (D4-4, `Stage4-ViewingSurface-Plan.md` §3); Stage 8 T5 reads the packet
// and edits both (D8-8, D8-9, `Stage8-SaveExport-Plan.md` §3.3).
//
// ---------------------------------------------------------------------------------------------
// TWO HALVES, AND A DISAGREEMENT IS NEVER HIDDEN (D8-8)
// ---------------------------------------------------------------------------------------------
// The Info dictionary's eight fields are held as read (`title` ... `modificationDate`), and beside them the
// packet whole (`xmp`), which answers for each the value its XMP counterpart holds (`fromXmp`). Where both
// say something and they differ, `disagrees` says so and NEITHER IS CHOSEN: *Document Properties* shows
// both and says which reader shows which (guide A-32). Dates are compared as instants -- `D:20260831000000Z`
// and `2026-08-31T00:00:00Z` agree -- and a date either half cannot parse is compared as written.
//
// Editing writes BOTH halves, so they agree afterwards (`core/cmd/commands/MetadataCommands`): the Info
// field, and the packet by span (`core/doc/XmpPacket` -- every byte of a schema nobody here knows is kept).
// A malformed packet is shown as malformed and is never rewritten by an edit; the Info half is. A document
// with no packet gets none. Custom Info keys -- every key outside the eight whose value is a text string --
// are listed, edited and kept, in the order the file has them (`custom`).
//
// ---------------------------------------------------------------------------------------------
// THE MODIFICATION DATE (D8-9, the user's Q8)
// ---------------------------------------------------------------------------------------------
// A save that writes something writes `/ModDate`, and `xmp:ModifyDate` and `xmp:MetadataDate` where there
// is a packet, in the same update: `core/doc/SaveCoordinator` takes the clock and the sink writes it
// (`pdf/ops/MetadataOps`). No command sets a date, and the dates are not in `digest()`: an undo is not a
// change of date, and a document whose only difference would be the date is clean. After a save the model
// is read again from the file, so *Document Properties* shows the date written. `/CreationDate` and
// `/Producer` are never touched by a save.
//
// ---------------------------------------------------------------------------------------------
// WHAT THIS DELIBERATELY DOES NOT HOLD
// ---------------------------------------------------------------------------------------------
// The file's path, size and hash (`IDocumentBackend::documentId`), whether it was repaired
// (`repairReport`), whether it is encrypted and what it permits (`permissions`), and how many pages it has
// (`PageTree`). D4-4 lists all of those among what Document Properties SHOWS, and the dialog composes them
// from the backend it already has.
//
// ---------------------------------------------------------------------------------------------
// A DATE IS CARRIED AS IT WAS STORED
// ---------------------------------------------------------------------------------------------
// `/CreationDate` is specified as `D:YYYYMMDDHHmmSSOHH'mm'` and real producers write every variation of it,
// including some that are not dates at all. The raw string is therefore what this model holds, and
// `parseDate()` is offered beside it: a caller that can show a formatted date does so, and one looking at a
// malformed value shows **what the file says** rather than an invented substitute (Stage 4 guide A-28).

#ifndef RAWPAGE_CORE_DOC_METADATA_H
#define RAWPAGE_CORE_DOC_METADATA_H

#include "core/Result.h"
#include "core/doc/XmpPacket.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <optional>
#include <vector>

namespace rawpage::core {

// One custom key of the Info dictionary: its name as decoded (no slash, `#20` a space) and its text.
struct InfoEntry {
    QString key;
    QString value;
    bool operator==(const InfoEntry& other) const noexcept { return key == other.key && value == other.value; }
    bool operator!=(const InfoEntry& other) const noexcept { return !(*this == other); }
};

struct Metadata {
    // The eight fields, each the Info dictionary's and its XMP counterpart (the header).
    enum class Field { Title, Author, Subject, Keywords, Creator, Producer, Created, Modified };
    static constexpr int kFieldCount = 8;

    QString title;
    QString author;
    QString subject;
    QString keywords;
    QString creator;    // the application that made the ORIGINAL
    QString producer;   // the one that made the PDF

    // Raw, exactly as stored. See the header.
    QString creationDate;
    QString modificationDate;

    // From the file header (`%PDF-1.7`), not from the Info dictionary -- it is the other thing only
    // the file itself can say. Empty when the engine cannot report one.
    QString pdfVersion;

    // S8 T5 (D8-8): whether the document has an Info dictionary at all, and its keys outside the eight.
    bool hasInfo = false;
    std::vector<InfoEntry> custom;
    // S8 T5 (D8-8): the catalog's `/Metadata` packet -- absent, parsed or malformed.
    XmpPacket xmp;
    // S8 T5: why this document's metadata cannot be edited (encrypted, not read first-party); empty when it can.
    std::optional<Error> refusal;

    // True when nothing above carries a value. An empty Info dictionary is ORDINARY -- most
    // generated files have none -- and is not a failure (Stage 4 guide A-28).
    bool isEmpty() const noexcept;

    // The Info dictionary's value of `field`, and its key there (`Title`, ..., `ModDate`).
    QString info(Field field) const;
    void setInfo(Field field, const QString& value);
    static const char* infoKey(Field field);
    static XmpField xmpField(Field field);
    // What the packet says of `field`; nothing when there is no packet, it is malformed, or it does not say.
    std::optional<QString> fromXmp(Field field) const;
    // Both halves say something of `field` and it differs (the header): dates as instants.
    bool disagrees(Field field) const;
    std::vector<Field> disagreements() const;

    // What `Document::modelHash` reads: every field, the custom keys and the packet's bytes -- and NOT the two
    // Info dates, which only a save writes (the header).
    QByteArray digest() const;

    // `std::nullopt` when the string is absent or is not a PDF date. Accepts the ISO 32000-1 form
    // with or without its `D:` prefix and with any trailing part omitted, which is what producers
    // actually emit; the offset, when present, is applied.
    static std::optional<QDateTime> parseDate(const QString& stored);
    // An XMP date (ISO 8601, any trailing part omitted, `Z` or an offset). Nothing when it is not one.
    static std::optional<QDateTime> parseXmpDate(const QString& stored);
    // `when` as each half writes it (D8-9): `D:20261208143000+08'00'` (or `Z` at UTC) and
    // `2026-12-08T14:30:00+08:00` (or `Z`).
    static QString pdfDate(const QDateTime& when);
    static QString xmpDate(const QDateTime& when);
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_DOC_METADATA_H
