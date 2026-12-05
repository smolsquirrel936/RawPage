// pdf/cos/WritePlan -- what `FullWriter`'s options and `Linearizer` share: the objects a file reaches, held in memory,
// renumbered, packed and indexed. Stage 8 T4, decisions D8-4 and D8-5 (`Stage8-SaveExport-Plan.md` §3.1). Not listed
// in the plan's §4 before the code: it exists so that two writers spell an object stream, a cross-reference stream and
// a version claim one way.
//
// -------------------------------------------------------------------------------------------
// THE OPTIONS (D8-4)
// -------------------------------------------------------------------------------------------
// `WriteOptions{}` is Stage 7's rewrite, and `FullWriter::rewrite` sends it down Stage 7's own code, untouched, so its
// bytes cannot move (guide A-25 compares them with `37f67bc`'s). Each option is a COPY's (D8-2): it renumbers, or
// changes what a number resolves through, so no open document is ever moved onto its output.
//   * `objectStreams` -- every object that may be packed is written into object streams of at most
//     `kObjectsPerStream`, and the file is indexed by a cross-reference stream. NEVER PACKED: a stream, an object whose
//     generation is not 0, a signature dictionary (`isSignatureDictionary`) -- and, by `Linearizer`, the catalog and
//     every page (ISO 32000-1 F.2). An encrypted file is refused before any of this, so there is no encryption
//     dictionary to keep out.
//   * `renumber` -- every object numbered from 1 with no gap, generation 0: the catalog, then each page in page
//     order with what it reaches that no other page or tree node is, then everything else by its old number. A
//     reference to a number nothing writes becomes `null`, which is what every reader resolved it to before.
//   * `version` -- a header to write, as `major * 10 + minor` (14 for PDF 1.4 ... 17). **A target below what the
//     document uses is REPORTED, never claimed** (`versionNeeds`): every object that uses something a later version
//     introduced is listed with what it uses, and the file keeps its own header. Only when nothing is listed is the
//     target written, and then a catalog `/Version`, which would override the header, is removed. At 1.4 nothing is
//     packed: object and cross-reference streams are 1.5's (A-26).
//
// WHAT `versionNeeds` KNOWS -- a table, not a validator, in `WritePlan.cpp`: JPEG 2000 and the `Crypt` filter (1.5),
// JBIG2 (1.4), optional content (1.5), transparency -- a soft mask, a constant alpha under 1, a blend mode past
// `Normal`, a transparency group (1.4) -- the annotation types 1.5, 1.6 and 1.7 introduced, an XMP metadata stream
// (1.4), a portable collection and a Unicode file name (1.7), and a document whose header or catalog says 2.0, whose
// features this table does not know at all. What it does not list it cannot vouch for; the guide's A-26 reads the
// header PDFium sees.
//
// PORTABLE (`pdf/cos/` by rule): std C++ and QtCore, built by `portable-asan` and `portable-fuzz`.

#ifndef RAWPAGE_PDF_COS_WRITEPLAN_H
#define RAWPAGE_PDF_COS_WRITEPLAN_H

#include "core/Result.h"
#include "pdf/cos/CosObject.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rawpage::pdf::cos {

class XrefTable;

struct WriteOptions {
    bool objectStreams = false;
    bool renumber = false;
    int version = 0;   // 0 keeps the file's own; 14 ... 17 for PDF 1.4 ... 1.7

    bool operator==(const WriteOptions&) const = default;
};

// One object that uses something a later version introduced: `object` in the SOURCE's numbering (the catalog's for
// the document as a whole), `feature` a stable id (`JPXDecode`, `optionalContent`, `annotation:Redact`, ...), and
// the version it needs, as `WriteOptions::version` spells one.
struct VersionNeed {
    long long object = 0;
    std::string feature;
    int version = 0;

    bool operator==(const VersionNeed&) const = default;
};

// One object a writer will write: its value with every span cleared, its generation, and a stream's ENCODED data.
struct PlannedObject {
    long long generation = 0;
    CosObject value;
    std::optional<std::string> data;
};

namespace writeplan {

inline constexpr int kObjectsPerStream = 100;   // qpdf's own figure; a reader decodes a stream to find one object
inline constexpr int kMaxTreeDepth = 64;        // a page tree deeper than this is a loop or a hostile file

// What `FullWriter::reachable` walks, fetched and copied: every object `/Root` and `/Info` reach, by number.
std::map<long long, PlannedObject> reach(std::string_view source, XrefTable& table);

// `%PDF-x.y` from the file's first kilobyte (`%PDF-1.7` when there is none), and its version as `major * 10 + minor`.
std::string headerOf(std::string_view source);
int versionOf(std::string_view header);
// A catalog's `/Version` as the same number, or 0 when it has none that reads as one.
int catalogVersion(const CosObject& catalog);

// The pages under `/Root /Pages`, in page order, each once; `nodes` receives every tree node met. A node is an object
// with `/Type /Pages` or a `/Kids` array; a kid met twice, or past `kMaxTreeDepth`, is not followed again.
std::vector<long long> pages(const std::map<long long, PlannedObject>& objects, long long root,
                             std::set<long long>* nodes = nullptr);

// `renumber`'s order (see the header): old numbers, each once, every object of `objects` among them.
std::vector<long long> pageOrder(const std::map<long long, PlannedObject>& objects, long long root);

// `value` with every reference renumbered by `numbers`; a reference to a number not in it becomes `null`.
CosObject remapped(const CosObject& value, const std::map<long long, long long>& numbers);

// Every use of something introduced after `version`, each object and feature once, in object order.
std::vector<VersionNeed> versionNeeds(const std::map<long long, PlannedObject>& objects, long long root, int version);

// A signature or time-stamp dictionary (ISO 32000-1 12.8.1): `/Type /Sig` or `/DocTimeStamp`, or one holding both
// `/ByteRange` and `/Contents`. Never packed, and never carried into a copy by `pdf/ops/DocumentRewriter` (D8-35).
bool isSignatureDictionary(const CosObject& value);
// May `object` go into an object stream? Not a stream, generation 0, not a signature dictionary.
bool mayPack(const PlannedObject& object);

// One object stream: its members' numbers in order and their values, written as ISO 32000-1 7.5.7 says, Flate
// compressed. `dictionary` lacks `/Length`, which `serializeIndirect` adds.
struct PackedStream {
    std::vector<long long> members;
    CosObject dictionary;
    std::string data;
};
core::Result<PackedStream> pack(const std::vector<std::pair<long long, const CosObject*>>& members);

// A cross-reference row: type 0 (free: the next free number, a generation), 1 (an offset, a generation) or 2 (an
// object stream's number, an index in it).
struct XrefRow {
    int type = 0;
    long long field2 = 0;
    long long field3 = 0;
};

// The rows as a cross-reference stream's data -- `/W [1 width2 width3]`, the runs in number order -- and its `/Index`.
// `width2` is at least `minWidth2`, so a caller that must know the size before the offsets can fix it.
struct XrefStreamRows {
    std::string data;
    int width2 = 1;
    int width3 = 1;
    std::vector<CosObject> index;
};
XrefStreamRows xrefStreamRows(const std::map<long long, XrefRow>& rows, int minWidth2 = 1);

// The rows as one classic section, `xref` and its subsections, each entry twenty bytes.
std::string classicSection(const std::map<long long, XrefRow>& rows);

// THE VERSION A COPY CLAIMS (the header's `version`). `header` is the line to write; `written` when it is the target;
// `needs` what stands in the way when it is not; `pack` whether object streams may be written (not under a 1.4
// target -- `packingWithheld` -- and, when they are, the header is raised to 1.5 if it was lower, since they are
// 1.5's); `dropCatalogVersion` when the catalog's `/Version` must go so that it does not override the header.
struct VersionPlan {
    std::string header;
    bool written = false;
    std::vector<VersionNeed> needs;
    bool pack = false;
    bool packingWithheld = false;
    bool dropCatalogVersion = false;
};
VersionPlan planVersion(std::string_view source, const std::map<long long, PlannedObject>& objects, long long root,
                        int target, bool objectStreams);

// `catalog` without its `/Version` entry.
CosObject withoutVersion(const CosObject& catalog);

// The bytes needed to hold `value`, at least one.
int bytesFor(long long value);

} // namespace writeplan

} // namespace rawpage::pdf::cos

#endif // RAWPAGE_PDF_COS_WRITEPLAN_H
