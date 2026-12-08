// pdf/ops/MetadataOps -- the Info dictionary and the XMP packet: read first-party, composed from the model, dated by a
// save, and checked when read back. Stage 8 T5, decisions D8-8 and D8-9 (`Stage8-SaveExport-Plan.md` §3.3).
//
// READING. The trailer's `/Info`, resolved: each of the eight keys `core::Metadata` names, decoded as a PDF text string
// (`EmbeddedFileReader::decodeTextString` -- UTF-16BE or UTF-8 behind a mark, else PDFDocEncoding), and every OTHER key
// whose value is a text string as a custom key, in the file's order. A key's value that is a reference to a string is
// followed once. The catalog's `/Metadata` stream, decoded through its filters and parsed (`core::XmpPacket`); one that
// will not decode is read as an empty packet, which is malformed. An `/Info` that is no dictionary is no Info dictionary.
//
// COMPOSING (D8-8). Nothing is written for a model equal to the disk. Where the title, author, subject, keywords,
// creator or custom keys differ, the Info dictionary is written again FROM THE DISK'S: every key in its place, each one
// the model holds equal kept AS WRITTEN (its bytes, its encoding), each that differs as a new text string, each the model
// emptied or dropped taken out, each it adds after them -- and every key the model does not name (`/Trapped`, a custom
// key whose value is not text, `/CreationDate`, `/Producer`) kept. A document with none gets a new one, which the trailer
// names (`ObjectDelta::setInfo`). The packet's stream is written again only where the model's bytes differ from the
// disk's: the stream's dictionary kept but its filters and `/Length`, the bytes the model holds, UNFILTERED (PDF/A wants
// the packet readable as is). A document with no packet gets none.
//
// THE DATE (D8-9). When a save hands a date AND the update holds a change -- anything else it writes, or an edit above --
// `/ModDate` is written into the Info dictionary (a new one where there is none), and `xmp:ModifyDate` and
// `xmp:MetadataDate` into a parsed packet by span (inserted where it has none). Never instead of a change: an update that
// would hold the date alone holds nothing. `/CreationDate` and `/Producer` are never touched.
//
// CHECKED. What a compose wrote is what the file it wrote must read back as (`reconcile`): the fields and custom keys the
// model holds, the date where one was written, the packet's bytes exactly.

#ifndef RAWPAGE_PDF_OPS_METADATAOPS_H
#define RAWPAGE_PDF_OPS_METADATAOPS_H

#include "core/Result.h"
#include "core/doc/Metadata.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefTable.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <optional>

namespace rawpage::pdf::ops {

class MetadataOps {
public:
    // What the disk holds.
    struct Reading {
        core::Metadata metadata;     // `refusal` and `pdfVersion` unset: they are the backend's to say
        long long infoNumber = -1;   // the Info dictionary's object, when the trailer names one that is a dictionary
        long long packetNumber = -1; // the packet's stream object
    };
    static Reading read(cos::XrefTable& table);

    // What a compose wrote, and what the file it wrote must read back as.
    struct Expected {
        bool infoWritten = false;
        core::Metadata metadata;              // infoWritten: the fields and custom keys the Info dictionary holds
        std::optional<QString> modDate;       // the `/ModDate` written
        std::optional<QByteArray> packet;     // the packet's bytes written
    };

    // Composes `desired` (null: the disk's) and, when `modified` is set and `changed` -- the update holds something
    // else -- or the edit itself writes something, the date (the header). Refused by key, `delta` then unchanged, for an
    // Info object or a packet stream the update already writes for another reason.
    static core::Result<Expected> compose(cos::XrefTable& table, const Reading& disk, const core::Metadata* desired,
                                          const std::optional<QDateTime>& modified, bool changed, cos::ObjectDelta& delta);

    // `written` reads back as `expected` says.
    static core::Status reconcile(cos::XrefTable& written, const Expected& expected);
};

} // namespace rawpage::pdf::ops

#endif // RAWPAGE_PDF_OPS_METADATAOPS_H
