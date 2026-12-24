// pdf/ops/TypedTextWriter -- implementation. Stage 8c T5. See the header for why three spellings are kept.

#include "pdf/ops/TypedTextWriter.h"

#include "core/text/FaceLibrary.h"
#include "core/text/TextShaper.h"
#include "pdf/cos/ContentStreamBuilder.h"
#include "pdf/ops/AppearanceStreamBuilder.h"

#include <QCryptographicHash>

#include <algorithm>

namespace rawpage::pdf::ops {

using cos::CosObject;

namespace {

std::string hexOf(const std::string& bytes)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out = "<";
    for (const char c : bytes) {
        const auto b = static_cast<unsigned char>(c);
        out += kHex[b >> 4];
        out += kHex[b & 0x0F];
    }
    return out + '>';
}

} // namespace

void TypedTextWriter::name(const std::string& resource, cos::CosRef at)
{
    for (const Use& use : uses_) {
        if (use.resource == resource) return;
    }
    uses_.push_back(Use{resource, std::nullopt, at, QString()});
}

void TypedTextWriter::use(core::TypedFont face, const std::string& resource)
{
    for (const Use& use : uses_) {
        if (use.resource == resource) return;
    }
    uses_.push_back(Use{resource, face, cos::CosRef{}, QString()});
}

void TypedTextWriter::use(core::TypedFont face)
{
    use(face, core::typedFontSpec(face).resource);
}

void TypedTextWriter::use(const std::vector<core::TypedRun>& runs)
{
    for (const core::TypedRun& run : runs) {
        if (!run.embedded()) use(run.font);
    }
}

core::Status TypedTextWriter::use(const core::TypedLayout& layout)
{
    for (const core::TypedLine& line : layout.lines) {
        if (core::Status used = use(line, layout.size); !used) return used;
    }
    return {};
}

core::Status TypedTextWriter::use(const core::TypedLine& line, double size)
{
    const bool whole = line.paragraph && line.shapedLine >= 0
                       && lineDisplayedOutOfOrder(line.paragraph->lines[static_cast<std::size_t>(line.shapedLine)]);
    for (const core::TypedRun& run : line.runs) {
        if (!run.embedded()) {
            use(run.font);
            continue;
        }
        const QString& family = run.face->family();
        auto font = embedded_.find(family);
        if (font == embedded_.end()) {
            core::text::FaceLibrary* faces = core::typedTextFaces();
            std::shared_ptr<const std::string> bytes = faces != nullptr ? faces->bytes(family) : nullptr;
            if (!bytes) return core::Error{core::ErrorCode::NotFound, QLatin1String("error.font.noFace"), family};
            core::Result<EmbeddedFont> made = EmbeddedFont::make(family, std::move(bytes));
            if (!made) return made.error();
            font = embedded_.emplace(family, std::move(made).value()).first;
        }
        const core::text::ShapedRun& shaped =
            line.paragraph->lines[static_cast<std::size_t>(line.shapedLine)].runs[static_cast<std::size_t>(run.shaped)];
        shown_[RunKey{line.paragraph.get(), line.shapedLine, run.shaped}] =
            font->second.show(shaped, line.paragraph->text, size, !whole);
        const std::string resource = core::embeddedFontResource(family).toStdString();
        if (std::none_of(uses_.begin(), uses_.end(), [&](const Use& u) { return u.resource == resource; }))
            uses_.push_back(Use{resource, std::nullopt, cos::CosRef{}, family});
    }
    return {};
}

std::vector<CosObject::Entry> TypedTextWriter::fonts(AppearanceObjects& objects) const
{
    std::vector<Use> ordered = uses_;
    if (order_ == Order::ByFace) {
        // A named resource has no face; none is named in this order, and one would go first.
        std::stable_sort(ordered.begin(), ordered.end(), [](const Use& a, const Use& b) {
            const int left = a.face ? static_cast<int>(*a.face) : -1;
            const int right = b.face ? static_cast<int>(*b.face) : -1;
            return left < right;
        });
    }
    std::vector<CosObject::Entry> out;
    out.reserve(ordered.size());
    for (const Use& use : ordered) {
        cos::CosRef at = use.at;
        if (use.face) {
            at = AppearanceStreamBuilder::fontObject(*use.face, objects);
        } else if (!use.family.isEmpty()) {
            // The key: the family and a digest of what this subset holds -- each glyph, its width and its text.
            const EmbeddedFont& font = embedded_.at(use.family);
            QCryptographicHash digest(QCryptographicHash::Sha256);
            for (const auto& [glyph, width] : font.widths()) {
                digest.addData(QByteArray::number(glyph) + ':' + QByteArray::number(width, 'g', 10) + ';');
                const auto text = font.unicode().find(glyph);
                if (text != font.unicode().end())
                    digest.addData(QByteArrayView(reinterpret_cast<const char*>(text->second.data()),
                                                  static_cast<qsizetype>(text->second.size() * sizeof(char16_t))));
            }
            const std::string key = "font:" + use.resource + ':' + digest.result().toHex().left(16).toStdString();
            core::Result<cos::CosRef> written = font.write(objects, key);
            if (!written) {
                error_ = written.error();
                continue;
            }
            at = written.value();
        }
        out.push_back({use.resource, CosObject::makeReference(at.number, at.generation)});
    }
    return out;
}

bool TypedTextWriter::line(cos::ContentStreamBuilder& content, const core::TypedLine& line, double size, Empty empty,
                           std::string& resource) const
{
    const core::text::ShapedLine* shaped =
        line.paragraph && line.shapedLine >= 0 ? &line.paragraph->lines[static_cast<std::size_t>(line.shapedLine)] : nullptr;
    const bool whole = shaped != nullptr && lineDisplayedOutOfOrder(*shaped);
    if (whole) {
        const QStringView text = QStringView(line.paragraph->text).mid(shaped->start, shaped->inkEnd - shaped->start);
        content.raw("/Span << /ActualText " + hexTextString(text) + " >> BDC\n");
    }
    for (const core::TypedRun& run : line.runs) {
        const std::string name = run.embedded() ? core::embeddedFontResource(run.face->family()).toStdString()
                                                : std::string(core::typedFontSpec(run.font).resource);
        if (resource != name) {
            content.font(name, size);
            resource = name;
        }
        if (run.embedded()) {
            const auto at = shown_.find(RunKey{line.paragraph.get(), line.shapedLine, run.shaped});
            if (at == shown_.end() || at->second.empty()) {
                if (empty == Empty::Refuse) return false;
                continue;
            }
            content.raw(at->second);
            continue;
        }
        const std::string codes = AppearanceStreamBuilder::encodeText(run.font, run.text);
        if (codes.empty()) {
            if (empty == Empty::Refuse) return false;
            continue;
        }
        content.showText(codes);
    }
    if (whole) content.raw("EMC\n");
    return true;
}

bool TypedTextWriter::runs(cos::ContentStreamBuilder& content, const std::vector<core::TypedRun>& runs, double size,
                           Empty empty, std::optional<core::TypedFont>& face)
{
    for (const core::TypedRun& run : runs) {
        if (face != run.font) {
            content.font(core::typedFontSpec(run.font).resource, size);
            face = run.font;
        }
        const std::string codes = run.embedded() ? std::string() : AppearanceStreamBuilder::encodeText(run.font, run.text);
        if (codes.empty()) {
            if (empty == Empty::Refuse) return false;
            continue;
        }
        content.showText(codes);
    }
    return true;
}

void TypedTextWriter::placed(std::string& content, const core::TypedLine& line, double x, double y, double size, Number number,
                             const std::string& fill) const
{
    const core::text::ShapedLine* shaped =
        line.paragraph && line.shapedLine >= 0 ? &line.paragraph->lines[static_cast<std::size_t>(line.shapedLine)] : nullptr;
    const bool whole = shaped != nullptr && lineDisplayedOutOfOrder(*shaped);
    if (whole) {
        const QStringView text = QStringView(line.paragraph->text).mid(shaped->start, shaped->inkEnd - shaped->start);
        content += "/Span << /ActualText " + hexTextString(text) + " >> BDC\n";
    }
    for (const core::TypedRun& run : line.runs) {
        if (!run.embedded()) {
            placed(content, std::vector<core::TypedRun>{run}, x, y, size, number, fill);
        } else if (const auto at = shown_.find(RunKey{line.paragraph.get(), line.shapedLine, run.shaped});
                   at != shown_.end() && !at->second.empty()) {
            content += "BT /" + core::embeddedFontResource(run.face->family()).toStdString() + ' ' + number(size) + " Tf " + fill
                       + number(x) + ' ' + number(y) + " Td\n" + at->second + "ET\n";
        }
        x += run.width;
    }
    if (whole) content += "EMC\n";
}

void TypedTextWriter::placed(std::string& content, const std::vector<core::TypedRun>& runs, double x, double y, double size,
                             Number number, const std::string& fill)
{
    for (const core::TypedRun& run : runs) {
        const std::string codes = run.embedded() ? std::string() : AppearanceStreamBuilder::encodeText(run.font, run.text);
        if (!codes.empty()) {
            content += "BT /" + std::string(core::typedFontSpec(run.font).resource) + ' ' + number(size) + " Tf " + fill
                       + number(x) + ' ' + number(y) + " Td " + hexOf(codes) + " Tj ET\n";
        }
        x += run.width;
    }
}

} // namespace rawpage::pdf::ops
