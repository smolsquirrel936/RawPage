// tst_fieldappearance -- Stage 9 T4, guide cases A-18 … A-27 (`Stage9-Forms-Testing-Guide.md` §5.4; decisions D9-6 and
// D9-7, `Stage9-Forms-Plan.md` §3.1 and §3.2): every field's appearance `pdf/ops/FieldAppearanceBuilder` builds, WRITTEN
// into the fixture as an incremental update, and judged by what it shows, not by its bytes (guide §3.2):
//
//   * TEXT (§3.2 (1)): the file FLATTENED through the shipped path -- `FlattenContentCommand` over the fields, saved as a
//     copy, reopened -- and PDFium's text of each widget's rectangle equal to the display text; every spacing glyph
//     extracted as a character the content shows, not one the engine generated; no replacement character.
//   * BUTTONS (§3.2 (2)): `/AS` the value's state; the on state's glyph inks the inside, `Off` inks none.
//   * THE SAVED FILE (§3.2 (3)): reopened by the shipped backend, its form agrees with PDFium's reading (Stage 9 guide
//     A-11's check) and the conformance checker's `fieldAppearance` and `needAppearances` rules raise nothing. `pypdf`'s
//     and `qpdf --check`'s readings are by hand: with `RAWPAGE_FIELD_AP_DUMP` naming a folder, A-27 writes each saved
//     file there (the guide's §5.4 records the run).
//   * A-24 MEASURES, and grades nothing (D9-6): what PDFium draws for each field of `needappearances.pdf` against what
//     RawPage's appearance for the same value draws, printed as `A-24 |` lines.
//
// WHAT THIS DOES NOT COVER (convention 19). The write here is THIS FILE's -- `FormEdit` sets `/V`, `/DA`, `/AP`, `/AS`
// and `/AcroForm /DR` straight into an `ObjectDelta` -- not the product's: a value set through a command is T5's
// `SetFieldValuesCommand` and `FormFieldOps`, and nothing here holds them. A display text is passed as the label holds it;
// formatting it is T8's. Acrobat's and Firefox's readings -- and their regeneration of a field RawPage wrote -- are the
// walks' (M-04, M-08).

#include <catch2/catch_test_macros.hpp>

#include "WindowsFaces.h"
#include "core/backend.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/FlattenCommands.h"
#include "core/doc/Conformance.h"
#include "core/doc/Document.h"
#include "core/doc/FormModel.h"
#include "core/doc/SaveCoordinator.h"
#include "core/doc/TypedText.h"
#include "core/render/RenderRequest.h"
#include "core/text/PageTextModel.h"
#include "pdf/DocumentBackendImpl.h"
#include "pdf/cos/IncrementalWriter.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/AnnotationOps.h"
#include "pdf/ops/ConformanceChecker.h"
#include "pdf/ops/FieldAppearanceBuilder.h"
#include "pdf/ops/FormReader.h"
#include "pdf/ops/PageOps.h"
#include "platform/win/WinDurableFiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTextBoundaryFinder>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::PdfRect;
using pdf::cos::CosObject;
using pdf::ops::FieldAppearanceBuilder;
using pdf::ops::FieldAppearances;
using rawpage::tests::LentWindowsFaces;

namespace {

QString corpusFile(const QString& relative)
{
    return QStringLiteral(RAWPAGE_CORPUS_DIR "/") + relative;
}

std::string readBytes(const QString& path)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

QJsonObject label(const QString& relative)
{
    QFile file(corpusFile(relative));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(file.readAll()).object();
}

QString withoutSpaces(const QString& text)
{
    QString out;
    for (const QChar c : text) {
        if (!c.isSpace()) out += c;
    }
    return out;
}

// ---- Objects written into an update ------------------------------------------------------------------------

class DeltaObjects final : public pdf::ops::AppearanceObjects {
public:
    explicit DeltaObjects(pdf::cos::ObjectDelta& delta) : delta_(delta) {}
    pdf::cos::CosRef shared(const std::string& key, CosObject object) override
    {
        if (const auto at = refs_.find(key); at != refs_.end()) {
            if (pending_.erase(key) != 0) delta_.define(at->second.number, std::move(object));
            return at->second;
        }
        return refs_[key] = pdf::cos::CosRef{delta_.add(std::move(object)), 0};
    }
    pdf::cos::CosRef sharedStream(const std::string& key, CosObject dictionary, std::string data) override
    {
        if (const auto at = refs_.find(key); at != refs_.end()) {
            if (pending_.erase(key) != 0) delta_.define(at->second.number, std::move(dictionary), std::move(data));
            return at->second;
        }
        return refs_[key] = pdf::cos::CosRef{delta_.add(std::move(dictionary), std::move(data)), 0};
    }
    pdf::cos::CosRef reserved(const std::string& key) override
    {
        if (const auto at = refs_.find(key); at != refs_.end()) return at->second;
        pending_.insert(key);
        return refs_[key] = pdf::cos::CosRef{delta_.reserve(), 0};
    }

private:
    pdf::cos::ObjectDelta& delta_;
    std::map<std::string, pdf::cos::CosRef> refs_;
    std::set<std::string> pending_;
};

CosObject with(const CosObject& dictionary, const std::vector<CosObject::Entry>& changes)
{
    std::vector<CosObject::Entry> entries;
    std::set<std::string> done;
    for (const pdf::cos::CosDictEntry& entry : dictionary.entries()) {
        const auto change = std::find_if(changes.begin(), changes.end(), [&](const CosObject::Entry& c) { return c.key == entry.key; });
        if (change != changes.end()) {
            entries.push_back(*change);
            done.insert(entry.key);
        } else {
            entries.push_back({entry.key, entry.value});
        }
    }
    for (const CosObject::Entry& change : changes) {
        if (done.count(change.key) == 0) entries.push_back(change);
    }
    return CosObject::makeDictionary(std::move(entries));
}

// ---- A fixture, its fields set and their appearances built, written as one update ---------------------------

// The value a field is written with.
CosObject valueObject(const core::FormField& field, const core::FieldValue& value)
{
    if (value.form == core::ValueForm::Name) return CosObject::makeName(value.first().toStdString());
    if (value.form == core::ValueForm::List) {
        std::vector<CosObject> items;
        for (const QString& item : value.items) items.push_back(pdf::ops::AnnotationOps::textString(item));
        return CosObject::makeArray(std::move(items));
    }
    if (field.type == core::FieldType::CheckBox || field.type == core::FieldType::RadioButton)
        return CosObject::makeName(value.first().toStdString());
    return pdf::ops::AnnotationOps::textString(value.first());
}

class FormEdit {
public:
    explicit FormEdit(std::string original) : original_(std::move(original))
    {
        auto opened = pdf::cos::openWithRepair(original_);
        REQUIRE(opened);
        opened_ = std::make_unique<pdf::cos::OpenedFile>(std::move(opened.value()));
        auto walk = pdf::ops::PageOps::walk(opened_->table);
        REQUIRE(walk);
        walk_ = walk.value();
        reading_ = pdf::ops::FormReader::read(opened_->table, walk_);
        delta_ = std::make_unique<pdf::cos::ObjectDelta>(opened_->table);
        pdf::cos::IncrementalWriter::protectOriginal(opened_->table, *delta_);
        objects_ = std::make_unique<DeltaObjects>(*delta_);
    }

    const std::vector<core::FormField>& fields() const { return reading_.fields; }
    const core::FormField& field(const QString& name) const
    {
        for (const core::FormField& f : reading_.fields) {
            if (f.name == name) return f;
        }
        FAIL("no field " << name.toStdString());
        return reading_.fields.front();
    }

    // `field` (a copy, which a case may change) set to `value`, each widget's appearance built showing `display` and
    // written. The appearances, widget by widget.
    std::vector<FieldAppearances> set(core::FormField field, const core::FieldValue& value, const QString& display,
                                      const pdf::ops::FieldAppearanceOptions& options = {})
    {
        field.value = value;
        std::vector<FieldAppearances> out;
        for (int w = 0; w < static_cast<int>(field.widgets.size()); ++w) {
            auto built = FieldAppearanceBuilder::build(field, w, display, *objects_, options);
            INFO(field.name.toStdString() << " widget " << w);
            REQUIRE(built);
            const long long number = field.widgets[static_cast<std::size_t>(w)].object;
            REQUIRE(number >= 0);
            edits_[number] = FieldAppearanceBuilder::applied(object(number), built.value(), *objects_, "w" + std::to_string(number));
            for (const CosObject::Entry& font : built.value().resourceFonts) {
                if (std::none_of(fonts_.begin(), fonts_.end(), [&](const CosObject::Entry& e) { return e.key == font.key; })) fonts_.push_back(font);
            }
            out.push_back(std::move(built.value()));
        }
        REQUIRE(field.id.kind == core::FieldId::Kind::Object);
        std::vector<CosObject::Entry> changes{{"DA", CosObject::makeString(out.front().da.toStdString())}};
        if (!value.isAbsent()) changes.push_back({"V", valueObject(field, value)});
        edits_[field.id.object] = with(object(field.id.object), changes);
        // A widget of its own keeps no /DA of its own: the field's is the one written.
        for (const core::FieldWidget& widget : field.widgets) {
            if (widget.object != field.id.object && !widget.look.da.isEmpty())
                edits_[widget.object] = with(object(widget.object), {{"DA", CosObject::makeString(out.front().da.toStdString())}});
        }
        return out;
    }
    std::vector<FieldAppearances> set(const QString& name, const core::FieldValue& value, const QString& display)
    {
        return set(field(name), value, display);
    }

    // The original and the update -- with `/NeedAppearances` written as `needAppearances` when given (A-24's reading).
    std::string save(std::optional<bool> needAppearances = std::nullopt)
    {
        // /AcroForm /DR /Font gains every resource a /DA now names.
        pdf::cos::XrefTable& table = opened_->table;
        const CosObject* root = table.trailer().find("Root");
        REQUIRE(root != nullptr);
        REQUIRE(root->isReference());
        const CosObject catalog = object(root->reference().number);
        const CosObject* form = catalog.find("AcroForm");
        REQUIRE(form != nullptr);
        const long long formNumber = form->isReference() ? form->reference().number : -1;
        const CosObject acroForm = formNumber >= 0 ? object(formNumber) : *form;
        CosObject dr = CosObject::makeDictionary({});
        if (const CosObject* value = acroForm.find("DR")) dr = value->isReference() ? object(value->reference().number) : *value;
        CosObject fonts = CosObject::makeDictionary({});
        if (const CosObject* value = dr.find("Font")) fonts = value->isReference() ? object(value->reference().number) : *value;
        std::vector<CosObject::Entry> formChanges{{"DR", with(dr, {{"Font", with(fonts, fonts_)}})}};
        if (needAppearances) formChanges.push_back({"NeedAppearances", CosObject::makeBoolean(*needAppearances)});
        const CosObject newForm = with(acroForm, formChanges);
        if (formNumber >= 0) edits_[formNumber] = newForm;
        else edits_[root->reference().number] = with(catalog, {{"AcroForm", newForm}});
        for (const auto& [number, dictionary] : edits_) delta_->replace(number, dictionary);
        auto update = pdf::cos::IncrementalWriter::append(original_, table, *delta_);
        REQUIRE(update);
        return original_ + update.value().bytes;
    }

private:
    CosObject object(long long number)
    {
        if (const auto at = edits_.find(number); at != edits_.end()) return at->second;
        auto fetched = opened_->table.fetch(number);
        REQUIRE(fetched);
        return fetched.value().object;
    }

    std::string original_;
    std::unique_ptr<pdf::cos::OpenedFile> opened_;
    pdf::ops::PageWalk walk_;
    core::FormModel::Reading reading_;
    std::unique_ptr<pdf::cos::ObjectDelta> delta_;
    std::unique_ptr<DeltaObjects> objects_;
    std::map<long long, CosObject> edits_;
    std::vector<CosObject::Entry> fonts_;
};

core::FieldValue text(const QString& value)
{
    core::FieldValue v;
    v.form = core::ValueForm::Text;
    v.items << value;
    return v;
}

core::FieldValue name(const QString& value)
{
    core::FieldValue v;
    v.form = core::ValueForm::Name;
    v.items << value;
    return v;
}

core::FieldValue list(const QStringList& values)
{
    core::FieldValue v;
    v.form = core::ValueForm::List;
    v.items = values;
    return v;
}

// ---- Opening, flattening, reading back --------------------------------------------------------------------

struct Opened {
    QTemporaryDir directory;
    pdf::DocumentBackendImpl backend;
    core::DocumentHandle handle;
};

std::unique_ptr<Opened> openBytes(const std::string& bytes)
{
    auto opened = std::make_unique<Opened>();
    REQUIRE(opened->directory.isValid());
    const QString path = opened->directory.filePath(QStringLiteral("form.pdf"));
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(bytes.data(), static_cast<qint64>(bytes.size())) == static_cast<qint64>(bytes.size()));
    file.close();
    auto handle = opened->backend.open(path, nullptr);
    REQUIRE(handle);
    opened->handle = handle.value();
    return opened;
}

// `bytes` with every field baked into its page through the shipped flatten -- Stage 8's bake of each widget's own
// appearance -- saved as a copy and reopened.
std::unique_ptr<Opened> flattened(const std::string& bytes)
{
    std::unique_ptr<Opened> source = openBytes(bytes);
    core::Document document;
    REQUIRE(document.hydrate(source->backend, source->handle));
    core::FlattenOptions options;
    options.comments = false;
    options.fields = true;
    core::CommandJournal journal(std::move(document), source->backend.mutationSink(source->handle));
    const core::Status ran = journal.run(std::make_unique<core::FlattenContentCommand>(options));
    INFO((ran ? std::string() : std::string(ran.error().messageKey.data())));
    REQUIRE(ran);
    platform::win::WinDurableFiles durable;
    core::SaveCoordinator coordinator(source->backend, &durable);
    const QString target = source->directory.filePath(QStringLiteral("flattened.pdf"));
    REQUIRE(coordinator.saveACopy(journal, target));
    return openBytes(readBytes(target));
}

core::text::PageTextModel pageText(Opened& opened, int page)
{
    core::ITextExtractor* extractor = opened.backend.textExtractor(opened.handle);
    REQUIRE(extractor != nullptr);
    core::text::PageTextModel model;
    REQUIRE(extractor->extractPage(opened.handle, page, model));
    return model;
}

bool inside(const PdfRect& rect, double x, double y)
{
    return x >= rect.left() - 0.5 && x <= rect.right() + 0.5 && y >= rect.bottom() - 0.5 && y <= rect.top() + 0.5;
}

// The characters the content shows inside `rect`, by their boxes' centres -- none the engine generated.
std::vector<core::text::TextChar> charsIn(const core::text::PageTextModel& model, const PdfRect& rect)
{
    std::vector<core::text::TextChar> out;
    for (const core::text::TextChar& c : model.chars()) {
        if (c.isGenerated()) continue;
        if (inside(rect, c.box.left() + c.box.size.width / 2.0, c.box.bottom() + c.box.size.height / 2.0)) out.push_back(c);
    }
    return out;
}

QString textOf(const std::vector<core::text::TextChar>& chars)
{
    QString out;
    for (const core::text::TextChar& c : chars) out += QString::fromUcs4(&c.codepoint, 1);
    return out;
}

core::RasterImage render(Opened& opened, int page, double scale)
{
    const core::Page* entry = opened.backend.pages(opened.handle)->at(page);
    REQUIRE(entry != nullptr);
    const core::PdfSize size = entry->displaySize();
    core::render::RenderRequest request;
    request.document = opened.handle;
    request.pageIndex = page;
    request.deviceScale = scale;
    request.revision = core::Revision::initial();
    request.flags = core::render::RenderFlags::Annotations;
    request.tile = core::render::TileRect{0, 0, static_cast<int>(std::ceil(size.width * scale)),
                                          static_cast<int>(std::ceil(size.height * scale))};
    auto image = opened.backend.rasterizer(opened.handle)->raster(request);
    REQUIRE(image);
    return image.value();
}

// Pixels inside a page-space box (the page's origin bottom-left, `height` tall) that `wanted` accepts; BGRA.
template <typename Wanted>
int pixelsIn(const core::RasterImage& image, const PdfRect& box, double scale, double height, Wanted wanted)
{
    const int x0 = std::max(0, static_cast<int>(std::ceil(box.left() * scale)));
    const int x1 = std::min(image.width, static_cast<int>(std::floor(box.right() * scale)));
    const int y0 = std::max(0, static_cast<int>(std::ceil((height - box.top()) * scale)));
    const int y1 = std::min(image.height, static_cast<int>(std::floor((height - box.bottom()) * scale)));
    int n = 0;
    for (int y = y0; y < y1; ++y) {
        const auto* row = reinterpret_cast<const unsigned char*>(image.pixels.constData()) + static_cast<qsizetype>(y) * image.bytesPerLine;
        for (int x = x0; x < x1; ++x) {
            if (wanted(row + x * 4)) ++n;
        }
    }
    return n;
}

bool ink(const unsigned char* p) { return p[0] < 128 && p[1] < 128 && p[2] < 128; }
bool band(const unsigned char* p) { return std::abs(p[2] - 153) < 14 && std::abs(p[1] - 193) < 14 && std::abs(p[0] - 218) < 14; }
bool iconColour(const unsigned char* p) { return p[2] > 230 && p[1] > 180 && p[1] < 225 && p[0] < 50; }

PdfRect deflated(const PdfRect& r, double by)
{
    return PdfRect{core::PdfPoint{r.left() + by, r.bottom() + by},
                   core::PdfSize{std::max(r.size.width - 2.0 * by, 0.0), std::max(r.size.height - 2.0 * by, 0.0)}};
}

double pageHeight(Opened& opened, int page)
{
    return opened.backend.pages(opened.handle)->at(page)->displaySize().height;
}

// The border a widget's look takes room for, and where its text starts: the builder's rule (its header).
double innerOf(const core::FieldWidget& w)
{
    return w.look.border.empty() ? 0.0 : w.look.borderWidth;
}

QStringList displayOf(const QJsonObject& field)
{
    QStringList out;
    for (const QJsonValue line : field.value(QStringLiteral("display")).toArray()) out << line.toString();
    return out;
}

QJsonObject labelField(const QJsonObject& labels, const QString& name)
{
    for (const QJsonValue f : labels.value(QStringLiteral("fields")).toArray()) {
        if (f.toObject().value(QStringLiteral("name")).toString() == name) return f.toObject();
    }
    FAIL("no label for " << name.toStdString());
    return {};
}

// The characters a flatten ADDED to page `page` of `bytes`: the bake keeps the page's content and draws each widget's
// appearance after it, so what the content shows past the unflattened page's own characters is what the fields show.
std::vector<core::text::TextChar> appendedChars(const std::string& bytes, int page = 0)
{
    std::vector<core::text::TextChar> before;
    {
        std::unique_ptr<Opened> opened = openBytes(bytes);
        const core::text::PageTextModel model = pageText(*opened, page);
        for (const core::text::TextChar& c : model.chars()) {
            if (!c.isGenerated()) before.push_back(c);
        }
    }
    std::unique_ptr<Opened> flat = flattened(bytes);
    std::vector<core::text::TextChar> after;
    const core::text::PageTextModel model = pageText(*flat, page);
    for (const core::text::TextChar& c : model.chars()) {
        if (!c.isGenerated()) after.push_back(c);
    }
    REQUIRE(after.size() >= before.size());
    for (std::size_t i = 0; i < before.size(); ++i) REQUIRE(after[i].codepoint == before[i].codepoint);
    return std::vector<core::text::TextChar>(after.begin() + static_cast<std::ptrdiff_t>(before.size()), after.end());
}

// Whether a content stream uses operator `op`: a token of its own, between white space.
bool hasOperator(const std::string& data, const std::string& op)
{
    std::size_t at = 0;
    while (at < data.size()) {
        while (at < data.size() && std::isspace(static_cast<unsigned char>(data[at]))) ++at;
        const std::size_t end = data.find_first_of(" \t\r\n", at);
        if (data.compare(at, (end == std::string::npos ? data.size() : end) - at, op) == 0) return true;
        at = end == std::string::npos ? data.size() : end;
    }
    return false;
}

// Where a dump of saved files goes, if anywhere (the header).
void dumpText(const QByteArray& bytes, const QString& file)
{
    const QString folder = qEnvironmentVariable("RAWPAGE_FIELD_AP_DUMP");
    if (folder.isEmpty()) return;
    QDir().mkpath(folder);
    QFile out(folder + QLatin1Char('/') + file);
    REQUIRE(out.open(QIODevice::WriteOnly));
    out.write(bytes);
}

void dump(const std::string& bytes, const QString& stem)
{
    dumpText(QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())), stem + QStringLiteral(".pdf"));
}

struct Bounds {
    double left = 1e300, bottom = 1e300, right = -1e300, top = -1e300;
    bool empty() const { return left > right; }
};

// The page-space bounds of the pixels `wanted` accepts inside `box`.
template <typename Wanted>
Bounds boundsOf(const core::RasterImage& image, const PdfRect& box, double scale, double height, Wanted wanted)
{
    Bounds b;
    const int x0 = std::max(0, static_cast<int>(std::ceil(box.left() * scale)));
    const int x1 = std::min(image.width, static_cast<int>(std::floor(box.right() * scale)));
    const int y0 = std::max(0, static_cast<int>(std::ceil((height - box.top()) * scale)));
    const int y1 = std::min(image.height, static_cast<int>(std::floor((height - box.bottom()) * scale)));
    for (int y = y0; y < y1; ++y) {
        const auto* row = reinterpret_cast<const unsigned char*>(image.pixels.constData()) + static_cast<qsizetype>(y) * image.bytesPerLine;
        for (int x = x0; x < x1; ++x) {
            if (!wanted(row + x * 4)) continue;
            b.left = std::min(b.left, x / scale);
            b.right = std::max(b.right, (x + 1) / scale);
            b.top = std::max(b.top, height - y / scale);
            b.bottom = std::min(b.bottom, height - (y + 1) / scale);
        }
    }
    return b;
}


struct Expected {
    QString name;
    int page = 0;
    PdfRect rect;
    QString text;
    int quadding = 0;
    double inset = 0.0;
    bool comb = false;   // placed by cells, not by /Q (A-20's)
};

// Every text field and combo box of `relative` set to its label's value -- an empty one to a value of the case's -- and
// the text each widget should show.
std::string allText(const QString& relative, std::vector<Expected>& expected)
{
    const QJsonObject labels = label(QStringLiteral("labels/forms-") + QFileInfo(relative).completeBaseName() + QStringLiteral(".json"));
    FormEdit edit(readBytes(corpusFile(relative)));
    for (const core::FormField& field : edit.fields()) {
        if (field.type != core::FieldType::Text && field.type != core::FieldType::ComboBox) continue;
        const QJsonObject want = labelField(labels, field.name);
        QString value = want.value(QStringLiteral("value")).toString();
        QString shown = displayOf(want).join(QString());
        if (value.isEmpty()) value = shown = QStringLiteral("typed %1").arg(field.name);
        if (field.isPassword()) shown.clear();   // D9-5: no text drawn
        edit.set(field, text(value), field.type == core::FieldType::ComboBox ? displayOf(want).join(QString()) : value);
        for (const core::FieldWidget& w : field.widgets)
            expected.push_back(Expected{field.name, w.page, w.rect, shown, field.quadding, innerOf(w) + 1.0,
                                        (field.flags & core::FieldFlag::Comb) != 0 && field.maxLen.value_or(0) > 0});
    }
    return edit.save();
}

} // namespace

// ============================================================================================================
// A-18
// ============================================================================================================

TEST_CASE("field appearance text drawn is the display text in every text field and combo box", "[render][fieldappearance][A-18]")
{
    for (const QString& relative : {QStringLiteral("forms/every-type.pdf"), QStringLiteral("forms/hierarchy.pdf")}) {
        INFO(relative.toStdString());
        std::vector<Expected> expected;
        const std::string saved = allText(relative, expected);
        std::unique_ptr<Opened> flat = flattened(saved);
        std::map<int, core::text::PageTextModel> pages;
        int checked = 0;
        for (const Expected& e : expected) {
            INFO(e.name.toStdString());
            if (pages.count(e.page) == 0) pages.emplace(e.page, pageText(*flat, e.page));
            const std::vector<core::text::TextChar> chars = charsIn(pages.at(e.page), e.rect);
            const QString got = textOf(chars);
            CHECK(withoutSpaces(got) == withoutSpaces(e.text));
            // Every spacing glyph is shown, not generated: as many spaces as the text has.
            CHECK(got.count(QLatin1Char(' ')) == e.text.count(QLatin1Char(' ')));
            CHECK(!got.contains(QChar(0xFFFD)));
            if (chars.empty()) continue;
            ++checked;
            if (e.comb) continue;
            // QUADDING, by the glyphs' boxes.
            double left = 1e300, right = -1e300;
            for (const core::text::TextChar& c : chars) {
                left = std::min(left, c.box.left());
                right = std::max(right, c.box.right());
            }
            if (e.quadding == 0) CHECK(std::abs(left - (e.rect.left() + e.inset)) < 1.0);
            if (e.quadding == 1) CHECK(std::abs((left + right) / 2.0 - (e.rect.left() + e.rect.right()) / 2.0) < 1.0);
            if (e.quadding == 2) CHECK(std::abs(right - (e.rect.right() - e.inset)) < 1.0);
        }
        CHECK(checked > 5);
        std::cout << "A-18 | " << relative.toStdString() << ": " << expected.size() << " widgets set, " << checked
                  << " with text read back\n";
    }
}

// ============================================================================================================
// A-19
// ============================================================================================================

namespace {

// A layout's lines as text, spaces aside.
QStringList linesOf(const core::TypedLayout& layout)
{
    QStringList out;
    for (const core::TypedLine& line : layout.lines) {
        QString text;
        for (const core::TypedRun& run : line.runs) text += run.text;
        out << withoutSpaces(text);
    }
    return out;
}

// The characters of `rect` grouped into lines by their baselines, top first, spaces aside.
QStringList linesIn(const core::text::PageTextModel& model, const PdfRect& rect)
{
    std::map<long long, QString, std::greater<long long>> lines;
    for (const core::text::TextChar& c : charsIn(model, rect)) lines[std::llround(c.origin.y * 2.0)] += QString::fromUcs4(&c.codepoint, 1);
    QStringList out;
    for (const auto& [baseline, text] : lines) out << withoutSpaces(text);
    return out;
}

} // namespace

TEST_CASE("field appearance multiline breaks where the layout breaks Thai between words", "[render][fieldappearance][A-19]")
{
    LentWindowsFaces lent;
    SECTION("Latin, at the field's own size")
    {
        FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/every-type.pdf"))));
        const core::FormField& notes = edit.field(QStringLiteral("notes"));
        const QString value = QStringLiteral("Several words that will not fit on one line of this field, so the layout breaks them");
        const std::vector<FieldAppearances> built = edit.set(notes, text(value), value);
        const core::FieldWidget& w = notes.widgets.front();
        const double width = w.rect.size.width - 2.0 * (innerOf(w) + 1.0);
        auto layout = core::layoutTypedText(value, built.front().size, width, core::TypedFont::Simplified, core::TypedFaces::Embedded);
        REQUIRE(layout);
        REQUIRE(layout.value().lines.size() >= 2);
        std::unique_ptr<Opened> flat = flattened(edit.save());
        CHECK(linesIn(pageText(*flat, 0), w.rect) == linesOf(layout.value()));
    }
    SECTION("Thai, broken by Stage 8c's layout")
    {
        const QJsonObject labels = label(QStringLiteral("labels/forms-scripts-any.json"));
        QString sample;
        for (const QJsonValue s : labels.value(QStringLiteral("samples")).toArray()) {
            if (s.toObject().value(QStringLiteral("field")).toString() == QLatin1String("thai-multiline")) sample = s.toObject().value(QStringLiteral("sample")).toString();
        }
        REQUIRE(!sample.isEmpty());
        FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/scripts-any.pdf"))));
        const core::FormField& field = edit.field(QStringLiteral("thai-multiline"));
        const std::vector<FieldAppearances> built = edit.set(field, text(sample), sample);
        const core::FieldWidget& w = field.widgets.front();
        const double width = w.rect.size.width - 2.0 * (innerOf(w) + 1.0);
        auto layout = core::layoutTypedText(sample, built.front().size, width, core::TypedFont::Simplified, core::TypedFaces::Embedded);
        REQUIRE(layout);
        REQUIRE(layout.value().lines.size() >= 2);
        // Each line of the layout is one line of the appearance, a leading below the last: its own text matrix. (Thai is
        // set inside `/ActualText` where a cluster's glyphs cannot name their characters, and the engine places those
        // characters in the form's own space -- A-25's note -- so lines are read from the stream, the text from the page.)
        const std::string& data = built.front().normal->data;
        std::vector<double> baselines;
        for (std::size_t at = data.find(" Tm"); at != std::string::npos; at = data.find(" Tm", at + 3)) {
            const std::size_t lineStart = data.rfind('\n', at) + 1;
            const std::string line = data.substr(lineStart, at - lineStart);
            baselines.push_back(std::stod(line.substr(line.rfind(' ') + 1)));
        }
        int drawn = 0;
        for (const core::TypedLine& line : layout.value().lines) drawn += line.runs.empty() ? 0 : 1;
        REQUIRE(static_cast<int>(baselines.size()) == drawn);
        for (std::size_t i = 1; i < baselines.size(); ++i)
            CHECK(std::abs(baselines[i - 1] - baselines[i] - core::kTypedLeading * built.front().size) < 0.01);
        CHECK(withoutSpaces(textOf(appendedChars(edit.save()))) == withoutSpaces(sample));
    }
}

// ============================================================================================================
// A-20
// ============================================================================================================

TEST_CASE("field appearance a comb draws one grapheme cluster in each cell", "[render][fieldappearance][A-20]")
{
    LentWindowsFaces lent;
    for (const QString& value : {QStringLiteral("AB12CD34"), QStringLiteral("Ae\u0301B\u00E73")}) {
        INFO(value.toStdString());
        FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/every-type.pdf"))));
        const core::FormField& comb = edit.field(QStringLiteral("comb"));
        REQUIRE(comb.maxLen == 8);
        edit.set(comb, text(value), value);
        std::unique_ptr<Opened> flat = flattened(edit.save());
        const core::FieldWidget& w = comb.widgets.front();
        const double cell = w.rect.size.width / 8.0;
        std::map<int, QString> cells;
        for (const core::text::TextChar& c : charsIn(pageText(*flat, 0), w.rect)) {
            const double centre = c.box.left() + c.box.size.width / 2.0;
            const int index = static_cast<int>(std::floor((centre - w.rect.left()) / cell));
            REQUIRE(index >= 0);
            REQUIRE(index < 8);
            // The glyph's centre is inside its cell.
            CHECK(centre > w.rect.left() + index * cell);
            CHECK(centre < w.rect.left() + (index + 1) * cell);
            cells[index] += QString::fromUcs4(&c.codepoint, 1);
        }
        QStringList clusters;
        QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, value);
        qsizetype start = 0;
        while (finder.toNextBoundary() != -1) {
            clusters << value.mid(start, finder.position() - start);
            start = finder.position();
        }
        REQUIRE(static_cast<int>(cells.size()) == clusters.size());
        for (int i = 0; i < clusters.size(); ++i) {
            REQUIRE(cells.count(i) == 1);
            CHECK(cells.at(i).normalized(QString::NormalizationForm_C) == clusters[i].normalized(QString::NormalizationForm_C));
        }
    }
}

// ============================================================================================================
// A-21
// ============================================================================================================

TEST_CASE("field appearance auto-size is the largest size that fits and is searched once per geometry", "[render][fieldappearance][A-21]")
{
    FieldAppearanceBuilder::clearAutoSizeCache();
    FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/every-type.pdf"))));
    core::FormField autosize = edit.field(QStringLiteral("autosize"));
    REQUIRE(autosize.da.contains(QStringLiteral(" 0 Tf")));
    const core::FieldWidget& w = autosize.widgets.front();
    const double inner = innerOf(w);
    const double width = w.rect.size.width - 2.0 * (inner + 1.0);
    const double height = w.rect.size.height - 2.0 * inner;
    auto fits = [&](const QString& value, double size, bool multiline) {
        auto layout = core::layoutTypedText(value, size, multiline ? std::optional<double>(width) : std::nullopt,
                                            core::TypedFont::Simplified, core::TypedFaces::Embedded);
        REQUIRE(layout);
        return layout.value().width <= width
               && static_cast<double>(layout.value().lines.size()) * core::kTypedLeading * size <= height;
    };

    for (const QString& value : {QStringLiteral("small"), QStringLiteral("a rather longer value than the field was drawn for, to shrink")}) {
        INFO(value.toStdString());
        const long long before = FieldAppearanceBuilder::autoSizeSearches();
        const double size = edit.set(autosize, text(value), value).front().size;
        std::cout << "A-21 | \"" << value.toStdString() << "\": " << size << " pt\n";
        CHECK(FieldAppearanceBuilder::autoSizeSearches() == before + 1);
        CHECK(fits(value, size, false));
        CHECK(!fits(value, size + 0.5, false));
        // The same text in the same geometry is not searched again.
        CHECK(edit.set(autosize, text(value), value).front().size == size);
        CHECK(FieldAppearanceBuilder::autoSizeSearches() == before + 1);
    }

    // A multiline field: its lines' height is what bounds it.
    autosize.flags |= core::FieldFlag::Multiline;
    const QString many = QStringLiteral("one two three four five six seven eight nine ten eleven twelve");
    const double size = edit.set(autosize, text(many), many).front().size;
    std::cout << "A-21 | multiline \"" << many.toStdString() << "\": " << size << " pt\n";
    CHECK(fits(many, size, true));
    CHECK(!fits(many, size + 0.5, true));
    // The /DA keeps its 0, so a reader that regenerates sizes it too.
    CHECK(edit.set(autosize, text(many), many).front().da.contains(QStringLiteral(" 0 Tf")));
}

// ============================================================================================================
// A-22
// ============================================================================================================

TEST_CASE("field appearance check boxes and radio buttons draw their glyph on and nothing off", "[render][fieldappearance][A-22]")
{
    const std::vector<std::pair<QString, char>> styles{{QStringLiteral("check-check"), '4'},   {QStringLiteral("check-circle"), 'l'},
                                                       {QStringLiteral("check-cross"), '8'},   {QStringLiteral("check-diamond"), 'u'},
                                                       {QStringLiteral("check-square"), 'n'},  {QStringLiteral("check-star"), 'H'}};
    for (const bool on : {true, false}) {
        INFO((on ? "on" : "off"));
        FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/every-type.pdf"))));
        std::vector<std::pair<PdfRect, double>> boxes;
        for (const auto& [field, code] : styles) {
            INFO(field.toStdString());
            const core::FormField& f = edit.field(field);
            const std::vector<FieldAppearances> built = edit.set(f, name(on ? QStringLiteral("Yes") : QStringLiteral("Off")), QString());
            REQUIRE(built.front().states.size() == 2);
            CHECK(built.front().states[0].first == "Yes");
            CHECK(built.front().states[1].first == "Off");
            CHECK(built.front().state == (on ? QStringLiteral("Yes") : QStringLiteral("Off")));
            // The on state shows the style's ZapfDingbats code; Off shows no text at all.
            static constexpr char kHex[] = "0123456789ABCDEF";
            const std::string shown = std::string("<") + kHex[(code >> 4) & 0xF] + kHex[code & 0xF] + "> Tj";
            CHECK(built.front().states[0].second.data.find("/ZaDb") != std::string::npos);
            CHECK(built.front().states[0].second.data.find(shown) != std::string::npos);
            CHECK(built.front().states[1].second.data.find("BT") == std::string::npos);
            CHECK(built.front().da.startsWith(QStringLiteral("/ZaDb ")));
            boxes.emplace_back(f.widgets.front().rect, innerOf(f.widgets.front()));
        }
        std::unique_ptr<Opened> opened = openBytes(edit.save());
        const core::RasterImage image = render(*opened, 0, 3.0);
        const double height = pageHeight(*opened, 0);
        for (const auto& [rect, inner] : boxes) {
            const int n = pixelsIn(image, deflated(rect, inner + 1.0), 3.0, height, ink);
            if (on) CHECK(n > 40);
            else CHECK(n == 0);
        }
    }

    SECTION("a radio group's states follow its value, and buttons in unison switch together")
    {
        FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/every-type.pdf"))));
        const std::vector<FieldAppearances> choice = edit.set(QStringLiteral("choice"), name(QStringLiteral("B")), QString());
        REQUIRE(choice.size() == 3);
        CHECK(choice[0].state == QStringLiteral("Off"));
        CHECK(choice[1].state == QStringLiteral("B"));
        CHECK(choice[2].state == QStringLiteral("Off"));
        const core::FormField& unison = edit.field(QStringLiteral("unison"));
        REQUIRE((unison.flags & core::FieldFlag::RadiosInUnison) != 0);
        const std::vector<FieldAppearances> together = edit.set(unison, name(QStringLiteral("same")), QString());
        REQUIRE(together.size() == 3);
        CHECK(together[0].state == QStringLiteral("same"));
        CHECK(together[1].state == QStringLiteral("same"));
        CHECK(together[2].state == QStringLiteral("Off"));
        // A radio button whose glyph is the circle is drawn round: its border and background curves, no rectangle. (The
        // fixture's radios have neither, so a copy is given both.)
        core::FormField bordered = unison;
        bordered.widgets.front().look.border = {0.0};
        bordered.widgets.front().look.background = {1.0};
        pdf::ops::CollectedAppearanceObjects scratch;
        const auto round = FieldAppearanceBuilder::build(bordered, 0, QString(), scratch);
        REQUIRE(round);
        CHECK(hasOperator(round.value().states[1].second.data, "c"));
        CHECK(!hasOperator(round.value().states[1].second.data, "re"));

        std::unique_ptr<Opened> opened = openBytes(edit.save());
        const core::RasterImage image = render(*opened, 0, 3.0);
        const double height = pageHeight(*opened, 0);
        const core::FormField& field = edit.field(QStringLiteral("choice"));
        for (int i = 0; i < 3; ++i) {
            const core::FieldWidget& w = field.widgets[static_cast<std::size_t>(i)];
            const int n = pixelsIn(image, deflated(w.rect, innerOf(w) + 1.0), 3.0, height, ink);
            if (i == 1) CHECK(n > 40);
            else CHECK(n == 0);
        }
    }
}

// ============================================================================================================
// A-23
// ============================================================================================================

TEST_CASE("field appearance a combo box draws its value and a list box marks its chosen rows", "[render][fieldappearance][A-23]")
{
    FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/every-type.pdf"))));
    edit.set(QStringLiteral("country"), text(QStringLiteral("TW")), QStringLiteral("Taiwan"));
    CHECK(FieldAppearanceBuilder::displayText(edit.field(QStringLiteral("country"))) == QStringLiteral("Taiwan"));
    edit.set(QStringLiteral("city"), text(QStringLiteral("Reykjavik")), QStringLiteral("Reykjavik"));
    core::FormField fruit = edit.field(QStringLiteral("fruit"));
    edit.set(fruit, text(QStringLiteral("pear")), QString());
    core::FormField tags = edit.field(QStringLiteral("tags"));
    const std::vector<FieldAppearances> tagged = edit.set(tags, list({QStringLiteral("render"), QStringLiteral("cache")}), QString());
    const std::string saved = edit.save();

    std::unique_ptr<Opened> flat = flattened(saved);
    const core::text::PageTextModel page = pageText(*flat, 0);
    CHECK(textOf(charsIn(page, edit.field(QStringLiteral("country")).widgets.front().rect)) == QStringLiteral("Taiwan"));
    CHECK(textOf(charsIn(page, edit.field(QStringLiteral("city")).widgets.front().rect)) == QStringLiteral("Reykjavik"));

    std::unique_ptr<Opened> opened = openBytes(saved);
    const core::RasterImage image = render(*opened, 0, 3.0);
    const double height = pageHeight(*opened, 0);
    struct List {
        const core::FormField* field;
        std::vector<int> chosen;
        double size;
    };
    fruit.selected.clear();
    tags.selected = {0, 2};
    for (const List& l : {List{&fruit, {1}, 10.0}, List{&tags, {0, 2}, tagged.front().size}}) {
        INFO(l.field->name.toStdString());
        const core::FieldWidget& w = l.field->widgets.front();
        const double inner = innerOf(w);
        const double row = core::kTypedLeading * l.size;
        QStringList visible;
        for (int i = 0; i < static_cast<int>(l.field->options.size()); ++i) {
            const double top = w.rect.top() - inner - i * row;
            if (top - row < w.rect.bottom() + inner - 1e-9) break;
            visible << l.field->options[static_cast<std::size_t>(i)].display;
            // The row's right part, which no option's text reaches: the engine draws text with coloured fringes, a few
            // of which match the band's colour (measured at T4: 2 to 6 pixels a row).
            const PdfRect rowRect{core::PdfPoint{w.rect.right() - inner - 41.0, top - row + 1.0}, core::PdfSize{40.0, row - 2.0}};
            const int marked = pixelsIn(image, rowRect, 3.0, height, band);
            const bool chosen = std::find(l.chosen.begin(), l.chosen.end(), i) != l.chosen.end();
            const Bounds whole = boundsOf(image, w.rect, 3.0, height, band);
            INFO("row " << i << " [" << rowRect.bottom() << ", " << rowRect.top() << "]: " << marked << " band pixels; the band spans ["
                        << whole.bottom << ", " << whole.top << "]");
            if (chosen) CHECK(marked > 200);
            else CHECK(marked == 0);
        }
        CHECK(withoutSpaces(textOf(charsIn(page, w.rect))) == withoutSpaces(visible.join(QString())));
    }
}

// ============================================================================================================
// A-24
// ============================================================================================================

TEST_CASE("field appearance NeedAppearances measured what the engine draws for an untouched field", "[render][fieldappearance][A-24]")
{
    // THREE READINGS of each widget's rectangle, at 144 dpi: the file as it is; the file with RawPage's appearance built
    // for every field's own value, /NeedAppearances left true (D9-6); and the same with it written false. Pixels below
    // 224 in any channel are DRAWN; below 128 in all three, DARK (text and glyphs). Not graded.
    const std::string original = readBytes(corpusFile(QStringLiteral("forms/needappearances.pdf")));
    struct Row {
        QString name;
        QString type;
        bool had;
        PdfRect rect;
    };
    std::vector<Row> rows;
    std::string kept, cleared;
    {
        FormEdit edit(original);
        for (const core::FormField& field : edit.fields()) {
            edit.set(field, field.value, FieldAppearanceBuilder::displayText(field));
            for (const core::FieldWidget& w : field.widgets)
                rows.push_back(Row{field.name, QString(core::fieldTypeName(field.type)), w.appearance, w.rect});
        }
        kept = edit.save();
    }
    {
        FormEdit edit(original);
        for (const core::FormField& field : edit.fields()) edit.set(field, field.value, FieldAppearanceBuilder::displayText(field));
        cleared = edit.save(false);
    }
    std::unique_ptr<Opened> asIs = openBytes(original);
    std::unique_ptr<Opened> withOurs = openBytes(kept);
    std::unique_ptr<Opened> ownOnly = openBytes(cleared);
    const core::RasterImage a = render(*asIs, 0, 2.0);
    const core::RasterImage b = render(*withOurs, 0, 2.0);
    const core::RasterImage c = render(*ownOnly, 0, 2.0);
    const double height = pageHeight(*asIs, 0);
    auto drawn = [](const unsigned char* p) { return p[0] < 224 || p[1] < 224 || p[2] < 224; };
    auto differing = [&](const core::RasterImage& x, const core::RasterImage& y, const PdfRect& box) {
        int n = 0;
        const int x0 = static_cast<int>(std::ceil(box.left() * 2.0)), x1 = static_cast<int>(std::floor(box.right() * 2.0));
        const int y0 = static_cast<int>(std::ceil((height - box.top()) * 2.0)), y1 = static_cast<int>(std::floor((height - box.bottom()) * 2.0));
        for (int yy = y0; yy < y1; ++yy) {
            for (int xx = x0; xx < x1; ++xx) {
                const qsizetype at = static_cast<qsizetype>(yy) * x.bytesPerLine + xx * 4;
                if (std::memcmp(x.pixels.constData() + at, y.pixels.constData() + at, 3) != 0) ++n;
            }
        }
        return n;
    };
    for (const Row& r : rows) {
        std::cout << "A-24 | " << r.name.toStdString() << " | " << r.type.toStdString() << " | " << (r.had ? "has /AP" : "no /AP")
                  << " | as is " << pixelsIn(a, r.rect, 2.0, height, drawn) << " drawn " << pixelsIn(a, r.rect, 2.0, height, ink) << " dark"
                  << " | RawPage's, flag kept " << pixelsIn(b, r.rect, 2.0, height, drawn) << " drawn " << pixelsIn(b, r.rect, 2.0, height, ink)
                  << " dark, " << differing(a, b, r.rect) << " differ from as is"
                  << " | RawPage's, flag false " << pixelsIn(c, r.rect, 2.0, height, drawn) << " drawn " << pixelsIn(c, r.rect, 2.0, height, ink)
                  << " dark, " << differing(a, c, r.rect) << " differ from as is\n";
    }
    CHECK(rows.size() >= 9);
}

// ============================================================================================================
// A-25
// ============================================================================================================

namespace {

bool windows1252(const QString& text)
{
    for (const char32_t c : text.toUcs4()) {
        if (c == U'\r' || c == U'\n') continue;
        if (!core::winAnsiCode(c)) return false;
    }
    return true;
}

} // namespace

TEST_CASE("field appearance a value in any script is drawn and its DA names the face DR holds with no program", "[render][fieldappearance][A-25]")
{
    LentWindowsFaces lent;
    const QJsonObject labels = label(QStringLiteral("labels/forms-scripts-any.json"));
    FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/scripts-any.pdf"))));
    struct Typed {
        QString field;
        QString sample;
        PdfRect rect;
        QString resource;
    };
    std::vector<Typed> typed;
    for (const QJsonValue s : labels.value(QStringLiteral("samples")).toArray()) {
        const QString field = s.toObject().value(QStringLiteral("field")).toString();
        const QString sample = s.toObject().value(QStringLiteral("sample")).toString();
        if (field == QLatin1String("thai-multiline")) continue;   // A-19's
        INFO(field.toStdString());
        const core::FormField& f = edit.field(field);
        const std::vector<FieldAppearances> built = edit.set(f, text(sample), sample);
        const std::optional<core::DefaultAppearance> da = core::DefaultAppearance::parse(built.front().da);
        REQUIRE(da);
        if (windows1252(sample)) CHECK(da->font == QStringLiteral("Helv"));
        else CHECK(core::embeddedFamilyByResource(da->font).has_value());
        REQUIRE(built.front().resourceFonts.size() == 1);
        CHECK(QString::fromStdString(built.front().resourceFonts.front().key) == da->font);
        typed.push_back(Typed{field, sample, f.widgets.front().rect, da->font});
    }
    REQUIRE(typed.size() >= 10);
    std::cout << "A-25 | " << typed.size() << " scripts:";
    for (const Typed& one : typed) std::cout << ' ' << one.field.toStdString();
    std::cout << '\n';
    // A Latin value names /Helv.
    const core::FormField& latin = edit.field(typed.front().field);
    CHECK(edit.set(latin, text(QStringLiteral("plain Latin, caf\u00E9")), QStringLiteral("plain Latin, caf\u00E9")).front().da.startsWith(QStringLiteral("/Helv ")));
    edit.set(latin, text(typed.front().sample), typed.front().sample);
    const std::string saved = edit.save();
    dump(saved, QStringLiteral("scripts-any-built"));

    // /AcroForm /DR holds each resource, an embedded family's with NO font program.
    auto opened = pdf::cos::openWithRepair(saved);
    REQUIRE(opened);
    pdf::cos::XrefTable& table = opened.value().table;
    auto fetch = [&](const CosObject& value) {
        if (!value.isReference()) return value;
        auto object = table.fetch(value.reference().number);
        REQUIRE(object);
        return object.value().object;
    };
    const CosObject catalog = fetch(*table.trailer().find("Root"));
    const CosObject fonts = fetch(fetch(fetch(catalog.get("AcroForm")).get("DR")).get("Font"));
    for (const Typed& t : typed) {
        INFO(t.field.toStdString());
        const CosObject* font = fonts.find(t.resource.toStdString());
        REQUIRE(font != nullptr);
        const CosObject dictionary = fetch(*font);
        if (t.resource == QLatin1String("Helv")) continue;
        CHECK(dictionary.get("Subtype").text() == "Type0");
        const CosObject cid = fetch(dictionary.get("DescendantFonts").items().front());
        const CosObject descriptor = fetch(cid.get("FontDescriptor"));
        CHECK(!descriptor.has("FontFile"));
        CHECK(!descriptor.has("FontFile2"));
        CHECK(!descriptor.has("FontFile3"));
    }

    // READ BACK ONE FIELD AT A TIME. A line set out of its logical order -- right to left, an Indic reordering -- and a
    // cluster whose glyphs cannot each name their characters are written inside `/ActualText` (Stage 8c, D8c-5), and the
    // engine places those characters in the FORM's own space, not the page's (measured at T4: Hebrew and Arabic within
    // 25 points of the page's origin), so a field's rectangle cannot find them. What a field adds to its page's text is
    // read instead: the page with that field alone set, flattened, against the page unflattened.
    for (const Typed& t : typed) {
        INFO(t.field.toStdString());
        FormEdit one(readBytes(corpusFile(QStringLiteral("forms/scripts-any.pdf"))));
        one.set(one.field(t.field), text(t.sample), t.sample);
        const std::vector<core::text::TextChar> chars = appendedChars(one.save());
        CHECK(withoutSpaces(textOf(chars)) == withoutSpaces(t.sample));
        for (const core::text::TextChar& c : chars) {
            CHECK(c.codepoint != 0xFFFD);
            CHECK(!c.isUnmapped());
        }
    }
}

// ============================================================================================================
// A-26
// ============================================================================================================


TEST_CASE("field appearance a push button places its caption and icon by its layout and pushed writes R and D", "[render][fieldappearance][A-26]")
{
    FormEdit probe(readBytes(corpusFile(QStringLiteral("forms/every-type.pdf"))));
    const core::FormField base = probe.field(QStringLiteral("icon-over"));
    REQUIRE(base.widgets.front().look.icon.isValid());
    REQUIRE(base.widgets.front().look.caption == QStringLiteral("Both"));

    for (int layout = 0; layout <= 6; ++layout) {
        INFO("/TP " << layout);
        FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/every-type.pdf"))));
        core::FormField button = base;
        button.widgets.front().look.layout = layout;
        edit.set(button, core::FieldValue{}, QString());
        const std::string saved = edit.save();
        const PdfRect rect = button.widgets.front().rect;

        std::unique_ptr<Opened> flat = flattened(saved);
        const std::vector<core::text::TextChar> caption = charsIn(pageText(*flat, 0), rect);
        std::unique_ptr<Opened> opened = openBytes(saved);
        const Bounds icon = boundsOf(render(*opened, 0, 4.0), rect, 4.0, pageHeight(*opened, 0), iconColour);

        CHECK(caption.empty() == (layout == 1));
        if (layout != 1) CHECK(textOf(caption) == QStringLiteral("Both"));
        CHECK(icon.empty() == (layout == 0));
        if (caption.empty() || icon.empty()) continue;
        Bounds text;
        for (const core::text::TextChar& c : caption) {
            text.left = std::min(text.left, c.box.left());
            text.right = std::max(text.right, c.box.right());
            text.bottom = std::min(text.bottom, c.box.bottom());
            text.top = std::max(text.top, c.box.top());
        }
        // A character's LOOSE box is the font's whole ascent and descent, which reaches past the caption's line box by up
        // to a few tenths of a point at this size: a point of slack.
        switch (layout) {
        case 2: CHECK(text.top <= icon.bottom + 1.0); break;    // caption below the icon
        case 3: CHECK(text.bottom >= icon.top - 1.0); break;    // above
        case 4: CHECK(text.left >= icon.right - 1.0); break;    // right of
        case 5: CHECK(text.right <= icon.left + 1.0); break;    // left of
        case 6: {                                               // over
            const double cx = (text.left + text.right) / 2.0, cy = (text.bottom + text.top) / 2.0;
            CHECK((cx > icon.left && cx < icon.right && cy > icon.bottom && cy < icon.top));
            break;
        }
        default: break;
        }
    }

    SECTION("push highlighting writes a rollover and a down appearance")
    {
        FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/every-type.pdf"))));
        core::FormField button = base;
        // The fixture's button is written with /H /P; invert highlighting draws the normal appearance alone.
        REQUIRE(button.widgets.front().look.highlight == QStringLiteral("P"));
        button.widgets.front().look.highlight = QStringLiteral("I");
        pdf::ops::CollectedAppearanceObjects scratch;
        const auto inverted = FieldAppearanceBuilder::build(button, 0, QString(), scratch);
        REQUIRE(inverted);
        CHECK(!inverted.value().rollover.has_value());
        CHECK(!inverted.value().down.has_value());
        button.widgets.front().look.highlight = QStringLiteral("P");
        const std::vector<FieldAppearances> built = edit.set(button, core::FieldValue{}, QString());
        REQUIRE(built.front().rollover.has_value());
        REQUIRE(built.front().down.has_value());
        // Pressed: the background darkened -- /MK /BG 0.25 0.4 0.75 at three quarters.
        CHECK(built.front().down->data.find("0.1875 0.3 0.5625 rg") != std::string::npos);
        CHECK(built.front().normal->data.find("0.25 0.4 0.75 rg") != std::string::npos);
        const std::string saved = edit.save();
        auto opened = pdf::cos::openWithRepair(saved);
        REQUIRE(opened);
        auto widget = opened.value().table.fetch(button.widgets.front().object);
        REQUIRE(widget);
        const CosObject* ap = widget.value().object.find("AP");
        REQUIRE(ap != nullptr);
        CHECK(ap->has("N"));
        CHECK(ap->has("R"));
        CHECK(ap->has("D"));
    }
}

// ============================================================================================================
// A-27
// ============================================================================================================

TEST_CASE("field appearance every field RawPage wrote is read back by the engine and raises no field rule", "[render][fieldappearance][A-27]")
{
    LentWindowsFaces lent;
    const QJsonObject labels = label(QStringLiteral("labels/forms-every-type.json"));
    FormEdit edit(readBytes(corpusFile(QStringLiteral("forms/every-type.pdf"))));
    std::map<QString, core::FieldValue> written;
    for (const core::FormField& field : edit.fields()) {
        if (!FieldAppearanceBuilder::draws(field.type)) continue;
        const QJsonObject want = labelField(labels, field.name);
        core::FieldValue value;
        const QJsonValue v = want.value(QStringLiteral("value"));
        if (v.isArray()) {
            QStringList items;
            for (const QJsonValue item : v.toArray()) items << item.toString();
            value = list(items);
        } else if (field.type == core::FieldType::CheckBox || field.type == core::FieldType::RadioButton) {
            value = name(v.toString());
        } else if (v.isString() && !v.toString().isEmpty() && !field.isPassword()) {
            value = text(v.toString());
        }
        QString shown = field.type == core::FieldType::ComboBox ? displayOf(want).join(QString()) : value.first();
        edit.set(field, value, shown);
        written.emplace(field.name, value);
    }
    const std::string saved = edit.save();
    dump(saved, QStringLiteral("every-type-built"));
    {
        // The values written, beside the dump, for pypdf's `/V` reading (§3.2 (3)): full name to items.
        QJsonObject values;
        for (const auto& [fieldName, value] : written) values.insert(fieldName, QJsonArray::fromStringList(value.items));
        dumpText(QJsonDocument(values).toJson(), QStringLiteral("every-type-built.values.json"));
    }

    // THE ENGINE AGREES (Stage 9 guide A-11's check): the shipped backend reopens it fillable.
    std::unique_ptr<Opened> opened = openBytes(saved);
    const core::FormModel* model = opened->backend.forms(opened->handle);
    REQUIRE(model != nullptr);
    const core::Status agreed = model->status();
    INFO((agreed ? std::string() : agreed.error().context.toStdString()));
    CHECK(agreed);
    // Every widget written has its appearance, and a button's /AS names a state its /N holds.
    for (const core::FormField& field : model->fields()) {
        if (written.count(field.name) == 0) continue;
        INFO(field.name.toStdString());
        const core::FieldValue& value = written.at(field.name);
        if (!value.isAbsent()) CHECK(field.value.items == value.items);
        for (const core::FieldWidget& w : field.widgets) {
            CHECK(w.appearance);
            if (field.type == core::FieldType::CheckBox || field.type == core::FieldType::RadioButton) CHECK(w.states.contains(w.state));
        }
    }
    // THE CONFORMANCE CHECKER raises neither field rule.
    auto reports = pdf::ops::ConformanceChecker::check(saved);
    REQUIRE(reports);
    for (const core::ConformanceReport& report : reports.value().reports) {
        CHECK(report.count(QStringLiteral("fieldAppearance")) == 0);
        CHECK(report.count(QStringLiteral("needAppearances")) == 0);
    }

    // And the other fixtures' text, as A-18 wrote it, for the by-hand readers.
    for (const QString& relative : {QStringLiteral("forms/hierarchy.pdf"), QStringLiteral("forms/needappearances.pdf")}) {
        std::vector<Expected> ignored;
        if (relative.endsWith(QLatin1String("hierarchy.pdf"))) {
            dump(allText(relative, ignored), QStringLiteral("hierarchy-built"));
            continue;
        }
        FormEdit needs(readBytes(corpusFile(relative)));
        for (const core::FormField& field : needs.fields()) needs.set(field, field.value, FieldAppearanceBuilder::displayText(field));
        const std::string bytes = needs.save();
        dump(bytes, QStringLiteral("needappearances-built"));
        auto checked = pdf::ops::ConformanceChecker::check(bytes);
        REQUIRE(checked);
        for (const core::ConformanceReport& report : checked.value().reports) CHECK(report.count(QStringLiteral("fieldAppearance")) == 0);
    }
}
