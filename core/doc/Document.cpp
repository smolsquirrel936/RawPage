// core/doc/Document -- implementation. Stage 3 T4. See the header for what the model holds.

#include "core/doc/Document.h"

#include <QCryptographicHash>

#include <cstring>

namespace rawpage::core {

namespace {

// The hash input is built by hand, big-endian and fixed-width, so the bytes -- and the hash -- do not
// depend on the host's endianness or on a Qt stream version. Not `QDataStream`: that needs a
// `QIODevice` open mode, which tools/layer-lint reads as a filesystem write, and a waiver for an
// in-memory buffer would put a false entry in the waiver census.
void addInt(QByteArray& out, qint64 value)
{
    const quint64 bits = static_cast<quint64>(value);
    for (int shift = 56; shift >= 0; shift -= 8)
        out.append(static_cast<char>((bits >> shift) & 0xFF));
}

void addReal(QByteArray& out, double value)
{
    quint64 bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    addInt(out, static_cast<qint64>(bits));
}

void addRect(QByteArray& out, const PdfRect& rect)
{
    addReal(out, rect.origin.x);
    addReal(out, rect.origin.y);
    addReal(out, rect.size.width);
    addReal(out, rect.size.height);
}

} // namespace

QByteArray Document::modelHash() const
{
    QByteArray buffer;
    addInt(buffer, pages_.count());
    for (const Page& page : pages_.pages()) {
        addInt(buffer, page.index());
        addInt(buffer, static_cast<qint64>(page.rotation()));
        addRect(buffer, page.mediaBox());
        addRect(buffer, page.cropBox());
        addRect(buffer, page.bleedBox());
        addRect(buffer, page.trimBox());
        addRect(buffer, page.artBox());
        const QByteArray label = page.label().toUtf8();
        addInt(buffer, label.size());       // length-prefixed, so one label cannot run into the next page
        buffer.append(label);
    }

    // The annotations (Stage 6 T3): the store's refusal, then every listing entry in page order --
    // what it resolved to, and a digest of the annotation's whole JSON, which carries every modelled
    // field (cached by the store: `AnnotationStore::annotationDigest` says why). Listed
    // twice, an annotation is hashed twice, because its two listings are two facts a revert restores.
    addInt(buffer, annotations_.status() ? 1 : 0);
    addInt(buffer, annotations_.pageCount());
    for (int page = 0; page < annotations_.pageCount(); ++page) {
        const std::vector<AnnotationListingEntry>& listing = annotations_.listing(page);
        addInt(buffer, static_cast<qint64>(listing.size()));
        for (const AnnotationListingEntry& entry : listing) {
            addInt(buffer, entry.fact.dictionary ? 1 : 0);
            if (!entry.annotation) {
                addInt(buffer, -1);
                continue;
            }
            buffer.append(annotations_.annotationDigest(*entry.annotation));   // its whole JSON, hashed once
        }
    }
    // The document-level attachments (Stage 6 T11): every file, every field, in the tree's order.
    buffer.append(attachments_.digest());
    // The outline (Stage 7 T11): every item, every field, in order, and whether it may be edited.
    buffer.append(outline_.digest());
    // The named destinations (Stage 7 T12): every entry, every field, in order, and whether they may be edited.
    buffer.append(destinations_.digest());
    // The layers (Stage 7 T17): every group, the order, the radio groups and the merges, and whether they may be edited.
    buffer.append(layers_.digest());
    // The tag tree (Stage 7 T18): every element and field, the languages, and whether it may be edited.
    buffer.append(tags_.digest());
    // The metadata (Stage 8 T5): every field a command can change, the custom keys and the packet -- not the dates.
    buffer.append(metadata_.digest());
    // The form (Stage 9 T3): every field, widget and action, the orders, and whether it may be changed.
    buffer.append(forms_.digest());
    return QCryptographicHash::hash(buffer, QCryptographicHash::Sha256);
}

Status Document::refreshFileState(const IDocumentBackend& backend)
{
    const RepairReport* repair = backend.repairReport(handle_);
    const DocumentId* id = backend.documentId(handle_);
    if (repair == nullptr || id == nullptr) {
        return Error{ErrorCode::NotFound, QLatin1String("error.open.notFound"),
                     QString::number(static_cast<qulonglong>(handle_.id))};
    }
    repair_ = *repair;
    id_ = *id;
    // S8 T5 (D8-9): the metadata as the save wrote it -- its modification date among it. A save writes everything the model
    // holds, so this is the model with the date the file now says.
    if (const Metadata* metadata = backend.metadata(handle_)) metadata_ = *metadata;
    return Status{};
}

Status Document::hydrate(const IDocumentBackend& backend, DocumentHandle handle)
{
    const PageTree* pages = backend.pages(handle);
    if (pages == nullptr) {
        return Error{ErrorCode::NotFound, QLatin1String("error.open.notFound"),
                     QString::number(static_cast<qulonglong>(handle.id))};
    }

    // Everything is read before anything is assigned, so a failure above leaves the document as it
    // was -- the same "partial application is a bug" rule a command lives under.
    const RepairReport* repair = backend.repairReport(handle);
    const Permissions* permissions = backend.permissions(handle);
    const DocumentId* id = backend.documentId(handle);
    const AnnotationStore* annotations = backend.annotations(handle);
    const Attachments* attachments = backend.attachments(handle);
    const Outline* outline = backend.outline(handle);
    const Destinations* destinations = backend.destinations(handle);
    const LayerTree* layers = backend.layers(handle);
    const TagTree* tags = backend.tags(handle);
    const Metadata* metadata = backend.metadata(handle);
    const FormModel* forms = backend.forms(handle);

    handle_ = handle;
    pages_ = *pages;
    repair_ = repair ? *repair : RepairReport{};
    permissions_ = permissions ? *permissions : Permissions{};
    id_ = id ? *id : DocumentId{};
    annotations_ = annotations ? *annotations : AnnotationStore{};
    attachments_ = attachments ? *attachments : Attachments{};
    outline_ = outline ? *outline
                       : Outline::refused(Error{ErrorCode::Unavailable, QLatin1String("error.edit.notAssessed"), QString()});
    destinations_ = destinations ? *destinations
                                 : Destinations::refused(Error{ErrorCode::Unavailable, QLatin1String("error.edit.notAssessed"), QString()});
    layers_ = layers ? *layers : LayerTree::refused(Error{ErrorCode::Unavailable, QLatin1String("error.edit.notAssessed"), QString()});
    tags_ = tags ? *tags : TagTree::refused(Error{ErrorCode::Unavailable, QLatin1String("error.edit.notAssessed"), QString()});
    if (metadata) {
        metadata_ = *metadata;
    } else {
        metadata_ = Metadata{};
        metadata_.refusal = Error{ErrorCode::Unavailable, QLatin1String("error.edit.notAssessed"), QString()};
    }
    forms_ = forms ? *forms : FormModel{};
    revision_ = Revision::initial();
    return Status{};
}

} // namespace rawpage::core
