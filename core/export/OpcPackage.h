// core/export/OpcPackage -- the ZIP of an Office Open XML package (a `.docx`, and at T16 a `.xlsx` and a `.pptx`), as
// BYTES. Stage 8 T15 (`Stage8-SaveExport-Plan.md` D8-27, D8-28; guide A-91).
//
// DETERMINISTIC AND MINIMAL (D8-28): the parts SORTED by name -- `[Content_Types].xml` sorts first, as Office expects it
// -- every entry dated 1980-01-01 00:00, the earliest a ZIP can say, no extra field, no comment, no data descriptor, no
// ZIP64 (a part past 4 GB is refused, and so is a package of 65,535 parts). The same parts give the same bytes, which is
// what lets a case say an export twice is byte-identical.
//
// DEFLATE FROM QTCORE: `qCompress` writes four bytes of length and then a zlib stream -- a two-byte header, the raw
// deflate a ZIP entry holds, and a four-byte Adler-32 -- so the entry is that stream with its six-byte head and four-byte
// tail cut off. `core/` links no zlib of its own (`Stamps.cpp` reads the same stream for a PDF). A part that is already
// compressed (a JPEG, a PNG) is STORED: deflating it again costs time and buys nothing.
//
// No file is written here: `pdf/ops/ExportOps::writeFlowFiles` puts the bytes on disk (`core/` writes no file).

#ifndef RAWPAGE_CORE_EXPORT_OPCPACKAGE_H
#define RAWPAGE_CORE_EXPORT_OPCPACKAGE_H

#include "core/Result.h"

#include <QString>

#include <cstdint>
#include <string>
#include <vector>

namespace rawpage::core {

class OpcPackage {
public:
    enum class Compression { Deflate, Store };

    // A part's name as the package spells it, with no leading slash: `word/document.xml`. Adding a name twice replaces it.
    void add(const QString& name, std::string bytes, Compression compression = Compression::Deflate);

    // The ZIP. Refused only past the limits above (`error.export.packageTooLarge`).
    Result<std::string> bytes() const;

    std::size_t parts() const noexcept { return parts_.size(); }
    // A part's bytes as added, or null: what a case reads without unzipping.
    const std::string* part(const QString& name) const noexcept;

    static std::uint32_t crc32(const std::string& bytes) noexcept;

private:
    struct Part {
        QString name;
        std::string bytes;
        Compression compression = Compression::Deflate;
    };
    std::vector<Part> parts_;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_EXPORT_OPCPACKAGE_H
