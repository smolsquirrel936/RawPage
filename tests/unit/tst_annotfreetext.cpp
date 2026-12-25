// tst_annotfreetext -- Stage 6 T7 headless: what the typed tools write, below the widgets
// (`Stage6-Annotations-Testing-Guide.md` §5.9; A-55, A-56's file half, A-57; A-27's and A-32's T7 halves;
// D6-7, D6-8, D6-34).
//
//   * A-55: a box, a callout and a typewriter -- made as the overlay makes them (`core::fittedFreeText` over a
//     `core::newAnnotation`), saved, read back: `FreeText` with no `/IT`, `/IT /FreeTextCallout` with `/CL`
//     and an arrow, `/IT /FreeTextTypeWriter` with no border -- and NO content stream changed (Q2): every
//     page's `/Contents` names the same objects, and each reads the same bytes. An edit of the text is ONE
//     `EditAnnotationCommand`, redrawn.
//   * A-56, the file half: each font the appearance names is the one D6-7 names -- Helvetica in WinAnsi, a
//     CJK collection as a Type0 over its UCS-2 CMap -- and NONE is embedded; `/DA` names a font the
//     appearance's resources hold and its text uses. A refused character reaches no file: the command is
//     refused by key, and the update is empty.
//   * A-57: the appearance DECODED first-party -- the content stream tokenized by `pdf/cos/Lexer`, each `Tj`
//     read in the encoding its `Tf` font names, with a WinAnsi table written HERE rather than the product's --
//     is the text typed, character for character, its line breaks aside (a line break is where a line
//     starts, not a character drawn).
//
// WHAT IT DOES NOT COVER (convention 19): the engine. Whether PDFium draws these characters at all is
// `tests/render/tst_typedtext.cpp`'s; whether the box sits where it was typed and what the screen shows is what
// the file says is `tests/composition/tst_typedink.cpp`'s; whether Acrobat and Firefox agree is M-06's.

#include <catch2/catch_test_macros.hpp>

#include "SaveSession.h"
#include "tests/support/TestFaces.h"
#include "core/cmd/RecoveryJournal.h"
#include "core/cmd/commands/AnnotationCommands.h"
#include "core/doc/Stamps.h"
#include "core/doc/TypedText.h"
#include "core/doc/XfdfCodec.h"
#include "core/text/FaceLibrary.h"
#include "core/text/TextShaper.h"
#include "pdf/cos/ContentStreamBuilder.h"
#include "pdf/cos/Lexer.h"
#include "pdf/cos/XrefRepair.h"
#include "pdf/ops/AnnotationOps.h"
#include "pdf/ops/AnnotationReader.h"
#include "pdf/ops/AppearanceStreamBuilder.h"
#include "pdf/ops/EmbeddedFileReader.h"
#include "pdf/ops/RevisionWriter.h"

#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace rawpage;
using core::AddAnnotationCommand;
using core::Annotation;
using core::AnnotationSubtype;
using core::FreeTextKind;
using core::TypedFont;
using pdf::cos::CosObject;

namespace {

constexpr std::int64_t kNow = 1791676800;   // 2026-10-11T00:00:00Z, a fixed instant
const QString kAuthor = QStringLiteral("Typed Tester");

std::string keyOf(const core::Error& error)
{
    return std::string(error.messageKey.data(), static_cast<std::size_t>(error.messageKey.size()));
}

std::string_view viewOf(const QByteArray& bytes)
{
    return std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

// A typed comment as `AnnotationOverlay::addFreeText` makes one: its frame's top-left at `topLeft`, fitted.
Annotation typed(FreeTextKind kind, const QString& text, core::PdfPoint topLeft, TypedFont han = TypedFont::Simplified,
                 int rotate = 0, int page = 0)
{
    Annotation a = core::newAnnotation(AnnotationSubtype::FreeText, page, kAuthor, kNow);
    a.intent = QString(core::freeTextIntent(kind));
    a.rotate = rotate;
    a.contents = text;
    a.color = {1.0, 0.0, 0.0};
    a.borderWidth = kind == FreeTextKind::Typewriter ? 0.0 : 1.0;
    a.defaultAppearance = core::freeTextDefaultAppearance(TypedFont::Helvetica, 12.0, a.color);
    const double inset = *a.borderWidth + core::kFreeTextPadding;
    a.rect = core::freeTextBoxAt(topLeft, kind == FreeTextKind::Typewriter ? 20.0 : 180.0, 12 * 1.2 + 2 * inset, rotate);
    if (kind == FreeTextKind::Callout) {
        a.lineEndings = {QStringLiteral("OpenArrow")};
        a.callout = core::calloutLeader(core::PdfPoint{topLeft.x - 60, topLeft.y - 60}, a.rect);
    }
    core::Result<Annotation> fitted = core::fittedFreeText(a, han);
    REQUIRE(fitted);
    return std::move(fitted).value();
}

struct ReadBack {
    QByteArray bytes;
    std::optional<pdf::cos::XrefTable> table;
    pdf::ops::PageWalk walk;
    core::AnnotationStore store;

    explicit ReadBack(QByteArray fileBytes) : bytes(std::move(fileBytes))
    {
        auto opened = pdf::cos::openWithRepair(viewOf(bytes));
        REQUIRE(opened);
        table.emplace(std::move(opened.value().table));
        auto walked = pdf::ops::PageOps::walk(*table);
        REQUIRE(walked);
        walk = std::move(walked).value();
        store = core::AnnotationStore::fromReading(pdf::ops::AnnotationReader::read(*table, walk));
    }
    CosObject object(long long number)
    {
        auto fetched = table->fetch(number);
        REQUIRE(fetched);
        return fetched.value().object;
    }
    CosObject resolved(const CosObject& value)
    {
        return value.isReference() ? object(value.reference().number) : value;
    }
    const Annotation* withNm(const QString& nm) const
    {
        for (const Annotation& a : store.all())
            if (a.nm == nm) return &a;
        return nullptr;
    }
    // The dictionary of the annotation with `/NM` `nm`, through the page listing that names it.
    CosObject dictionaryOf(const QString& nm)
    {
        const Annotation* a = withNm(nm);
        REQUIRE(a != nullptr);
        REQUIRE(a->id.kind == core::AnnotationId::Kind::Object);
        return object(a->id.object);
    }
    // The bytes every page's /Contents reads, page by page, each stream's own bytes as stored.
    std::vector<std::string> contentStreams()
    {
        std::vector<std::string> out;
        for (const pdf::ops::PageEntry& page : walk.pages) {
            const CosObject dictionary = object(page.number);
            const CosObject* contents = dictionary.find("Contents");
            std::string bytesOfPage = contents == nullptr ? std::string("<none>") : std::string();
            std::vector<CosObject> parts;
            if (contents != nullptr) {
                const CosObject value = resolved(*contents);
                if (value.isArray()) parts = value.items();
                else parts.push_back(*contents);
            }
            for (const CosObject& part : parts) {
                if (part.isReference()) bytesOfPage += "ref " + std::to_string(part.reference().number) + ":";
                const CosObject stream = resolved(part);
                if (stream.isStream()) bytesOfPage += std::string(stream.rawStreamData(table->source()));
            }
            out.push_back(std::move(bytesOfPage));
        }
        return out;
    }
};

QByteArray save(tests::SaveSession& session, const QString& keepAs)
{
    auto result = session.coordinator->save(*session.journal, session.path);
    INFO("save error: " << (result ? std::string() : keyOf(result.error()) + " " + result.error().context.toStdString()));
    REQUIRE(result);
    REQUIRE(result.value().kind == core::SaveOutcome::Kind::Saved);
    // Kept for `qpdf --check` (A-31), as every file the headless suite saves is.
    const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);
    REQUIRE(QDir().mkpath(dir));
    const QString target = QDir(dir).filePath(keepAs);
    QFile::remove(target);
    REQUIRE(QFile::copy(session.path, target));
    return tests::readAllBytes(session.path);
}

// ---- The first-party decoder (A-57) --------------------------------------------------------------------
// WinAnsiEncoding's codes 128 ... 159, from ISO 32000-1 Annex D -- WRITTEN HERE, not taken from the product,
// so a code the product maps wrong is read back as another character rather than agreed with.
constexpr char16_t kAnnexD[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178,
};

struct Decoded {
    QString text;                       // every Tj, in order, decoded by its font's encoding
    std::vector<std::string> fontsUsed; // every resource a Tf named, in order, once each
    QString failure;                    // why it could not be decoded, if it could not
};

Decoded decodeAppearance(ReadBack& file, const CosObject& form)
{
    Decoded out;
    const CosObject resources = file.resolved(form.get("Resources"));
    const CosObject fonts = file.resolved(resources.get("Font"));
    const std::string stream(form.rawStreamData(file.table->source()));
    pdf::cos::Lexer lexer(stream);
    std::string lastName;
    std::string encoding;
    std::vector<pdf::cos::Token> operands;
    for (pdf::cos::Token token = lexer.next(); !token.isEnd(); token = lexer.next()) {
        if (token.type != pdf::cos::TokenType::Keyword) {
            operands.push_back(token);
            continue;
        }
        if (token.text == "Tf" && operands.size() >= 2 && operands[operands.size() - 2].type == pdf::cos::TokenType::Name) {
            const std::string name = operands[operands.size() - 2].text;
            const CosObject* font = fonts.find(name);
            if (font == nullptr) {
                out.failure = QStringLiteral("Tf names %1, which the resources do not hold").arg(QString::fromStdString(name));
                return out;
            }
            const CosObject dictionary = file.resolved(*font);
            encoding = dictionary.get("Encoding").isName() ? dictionary.get("Encoding").text() : std::string();
            if (std::find(out.fontsUsed.begin(), out.fontsUsed.end(), name) == out.fontsUsed.end())
                out.fontsUsed.push_back(name);
        } else if (token.text == "Tj" && !operands.empty()) {
            const std::string& codes = operands.back().text;
            if (encoding == "WinAnsiEncoding") {
                for (const char c : codes) {
                    const auto b = static_cast<unsigned char>(c);
                    char16_t u = b;
                    if (b >= 0x80 && b < 0xA0) u = kAnnexD[b - 0x80];
                    if (u == 0 || b < 0x20) {
                        out.failure = QStringLiteral("code %1 has no WinAnsi character").arg(b);
                        return out;
                    }
                    out.text += QChar(u);
                }
            } else if (encoding.size() > 7 && encoding.compare(encoding.size() - 7, 7, "-UCS2-H") == 0) {
                if (codes.size() % 2 != 0) {
                    out.failure = QStringLiteral("an odd number of bytes for a two-byte CMap");
                    return out;
                }
                for (std::size_t i = 0; i < codes.size(); i += 2)
                    out.text += QChar(static_cast<char16_t>((static_cast<unsigned char>(codes[i]) << 8)
                                                            | static_cast<unsigned char>(codes[i + 1])));
            } else {
                out.failure = QStringLiteral("text in an encoding this decoder does not read: %1").arg(QString::fromStdString(encoding));
                return out;
            }
        }
        operands.clear();
    }
    return out;
}

QString withoutBreaks(QString text)
{
    text.remove(QLatin1Char('\r'));
    text.remove(QLatin1Char('\n'));
    text.replace(QLatin1Char('\t'), QLatin1Char(' '));
    return text;
}

} // namespace

// ==========================================================================================
// A-55: the three kinds, made, saved, read back; no content stream changes
// ==========================================================================================

TEST_CASE("a box a callout and a typewriter are saved as their intents say and no content stream changes", "[annotfreetext][A-55][A-27][A-32]")
{
    auto session = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(session);
    ReadBack original(session->openedBytes);
    const std::vector<std::string> before = original.contentStreams();

    const Annotation box = typed(FreeTextKind::Box, QStringLiteral("A text box, wrapped to its width by the layout."),
                                 core::PdfPoint{300, 780});
    const Annotation callout = typed(FreeTextKind::Callout, QStringLiteral("A callout"), core::PdfPoint{380, 640});
    const Annotation typewriter = typed(FreeTextKind::Typewriter, QStringLiteral("Typed in the margin"), core::PdfPoint{40, 60});
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(std::vector<Annotation>{box})));
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(std::vector<Annotation>{callout})));
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(std::vector<Annotation>{typewriter})));
    REQUIRE(session->journal->position() == 3);   // one gesture, one command, each
    ReadBack file(save(*session, QStringLiteral("S6T7-freetext-three.pdf")));

    const Annotation* b = file.withNm(box.nm);
    const Annotation* c = file.withNm(callout.nm);
    const Annotation* t = file.withNm(typewriter.nm);
    REQUIRE(b != nullptr);
    REQUIRE(c != nullptr);
    REQUIRE(t != nullptr);
    for (const Annotation* a : {b, c, t}) {
        CHECK(a->subtype == AnnotationSubtype::FreeText);
        CHECK(a->hasAppearance);
        CHECK(a->author == kAuthor);   // A-27: the identity keys
        CHECK(a->created.raw == core::PdfDate::fromUtcSeconds(kNow).raw);
        CHECK(core::DefaultAppearance::parse(a->defaultAppearance));
    }
    CHECK(b->intent.isEmpty());
    CHECK(b->contents == box.contents);
    CHECK(c->intent == QStringLiteral("FreeTextCallout"));
    CHECK(c->callout.size() == 6);
    CHECK(c->lineEndings == std::vector<QString>{QStringLiteral("OpenArrow")});
    CHECK(c->rectDifferences.size() == 4);
    CHECK(t->intent == QStringLiteral("FreeTextTypeWriter"));
    CHECK(t->borderWidth == std::optional<double>(0.0));
    // A-32: everything modelled reads back as made (within a written real's four decimals).
    for (const auto& [made, read] : {std::pair{&box, b}, std::pair{&callout, c}, std::pair{&typewriter, t}}) {
        CHECK(std::abs(made->rect.left() - read->rect.left()) < 1e-3);
        CHECK(std::abs(made->rect.top() - read->rect.top()) < 1e-3);
        CHECK(read->defaultAppearance == made->defaultAppearance);
    }

    // Q2: NO CONTENT STREAM CHANGED -- every page reads the same objects and the same bytes.
    const std::vector<std::string> after = file.contentStreams();
    REQUIRE(after.size() == before.size());
    for (std::size_t p = 0; p < after.size(); ++p) {
        INFO("page " << p + 1);
        CHECK(tests::sha256(QByteArray::fromStdString(after[p])) == tests::sha256(QByteArray::fromStdString(before[p])));
    }
}

TEST_CASE("free text edited in place is one command redrawn and keeps what it does not model", "[annotfreetext][A-55][A-26]")
{
    auto session = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(session);
    const Annotation box = typed(FreeTextKind::Box, QStringLiteral("First words"), core::PdfPoint{300, 780});
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(std::vector<Annotation>{box})));
    (void)save(*session, QStringLiteral("S6T7-freetext-before-edit.pdf"));

    // The overlay's edit: the text changed, refitted, ONE EditAnnotationCommand.
    const std::optional<std::size_t> index = session->journal->document().annotations().find(box.id);
    REQUIRE(index);
    Annotation edited = session->journal->document().annotations().at(*index);
    edited.contents = QStringLiteral("Second words, now long enough to wrap onto another line of the box");
    edited.modified = core::PdfDate::fromUtcSeconds(kNow + 60);
    core::Result<Annotation> fitted = core::fittedFreeText(edited, TypedFont::Simplified);
    REQUIRE(fitted);
    const std::size_t at = session->journal->position();
    REQUIRE(session->journal->run(std::make_unique<core::EditAnnotationCommand>(std::vector<Annotation>{fitted.value()})));
    CHECK(session->journal->position() == at + 1);
    ReadBack file(save(*session, QStringLiteral("S6T7-freetext-edited.pdf")));
    const Annotation* read = file.withNm(box.nm);
    REQUIRE(read != nullptr);
    CHECK(read->contents == fitted.value().contents);
    CHECK(std::abs(read->rect.size.height - fitted.value().rect.size.height) < 1e-3);
    CHECK(read->rect.size.height > box.rect.size.height);   // it grew to its lines
    // The appearance redrawn says the new text (A-57's decoder, here as a check on the edit).
    const CosObject dictionary = file.dictionaryOf(box.nm);
    const CosObject form = file.resolved(dictionary.get("AP").get("N"));
    REQUIRE(form.isStream());
    const Decoded decoded = decodeAppearance(file, form);
    INFO(decoded.failure.toStdString());
    CHECK(decoded.failure.isEmpty());
    CHECK(decoded.text == withoutBreaks(fitted.value().contents));

    // A FREE TEXT FROM THE FILE -- `annots-every-type.pdf`'s box, `/DA` `/Helv` and a `/DS` the model does not
    // hold -- given new text: redrawn by our builder, its `/DS` kept (D6-5).
    auto corpus = tests::openCopy("ordinary/annots-every-type.pdf");
    REQUIRE(corpus);
    const core::AnnotationStore& store = corpus->journal->document().annotations();
    std::optional<Annotation> producer;
    for (const Annotation& a : store.all()) {
        if (a.subtype == AnnotationSubtype::FreeText && a.intent.isEmpty()) {
            producer = a;
            break;
        }
    }
    REQUIRE(producer);
    Annotation renamed = *producer;
    renamed.contents = QStringLiteral("Edited in RawPage");
    renamed.modified = core::PdfDate::fromUtcSeconds(kNow);
    REQUIRE(corpus->journal->run(std::make_unique<core::EditAnnotationCommand>(std::vector<Annotation>{renamed})));
    ReadBack edited2(save(*corpus, QStringLiteral("S6T7-freetext-producer-edited.pdf")));
    REQUIRE(producer->id.kind == core::AnnotationId::Kind::Object);
    const CosObject was = ReadBack(corpus->openedBytes).object(producer->id.object);
    const CosObject now = edited2.object(producer->id.object);
    CHECK(now.get("DS") == was.get("DS"));
    CHECK_FALSE(now.get("AP").get("N") == was.get("AP").get("N"));   // a new appearance
    const Decoded redrawn = decodeAppearance(edited2, edited2.resolved(now.get("AP").get("N")));
    CHECK(redrawn.failure.isEmpty());
    CHECK(redrawn.text == QStringLiteral("Edited in RawPage"));
}

// ==========================================================================================
// A-56 and A-57: the faces, none embedded, and the appearance decoded
// ==========================================================================================

TEST_CASE("the appearance says what was typed in the faces D6-7 names and none is embedded", "[annotfreetext][A-56][A-57]")
{
    struct Typed {
        QString text;
        TypedFont han;
        const char* primary;   // the resource `/DA` must name
    };
    // Stage 8c T6 (D8c-4): no faces are lent in this case, so typed text is Stage 6's -- the case stands as written. With
    // faces lent, as the product lends them, CJK is embedded instead: the case below (Stage 8c guide A-22).
    const std::vector<Typed> cases{
        {QStringLiteral("café € “quoted”"), TypedFont::Simplified, "Helv"},
        {QStringLiteral("中文 繁體 日本語 한국어"), TypedFont::Traditional, "MSung"},
        {QStringLiteral("简体中文"), TypedFont::Simplified, "STSong"},
        {QStringLiteral("ひらがなと漢字\nand English"), TypedFont::Traditional, "KozMin"},
        {QStringLiteral("한국어 문장"), TypedFont::Simplified, "HYSMyeongJo"},
    };
    auto session = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(session);
    std::vector<Annotation> made;
    double y = 800;
    for (const Typed& t : cases) {
        made.push_back(typed(FreeTextKind::Box, t.text, core::PdfPoint{300, y}, t.han));
        y -= 80;
    }
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(made)));
    ReadBack file(save(*session, QStringLiteral("S6T7-freetext-scripts.pdf")));

    for (std::size_t i = 0; i < cases.size(); ++i) {
        INFO("case " << i << ": " << cases[i].text.toStdString());
        const CosObject dictionary = file.dictionaryOf(made[i].nm);
        const CosObject form = file.resolved(dictionary.get("AP").get("N"));
        REQUIRE(form.isStream());
        const Decoded decoded = decodeAppearance(file, form);
        INFO(decoded.failure.toStdString());
        REQUIRE(decoded.failure.isEmpty());
        // A-57: character for character, its line breaks aside.
        CHECK(decoded.text == withoutBreaks(cases[i].text));

        // /DA names the primary face, the resources hold it, and the text is set in it.
        const auto da = core::DefaultAppearance::parse(file.withNm(made[i].nm)->defaultAppearance);
        REQUIRE(da);
        CHECK(da->font.toStdString() == cases[i].primary);
        CHECK(std::find(decoded.fontsUsed.begin(), decoded.fontsUsed.end(), da->font.toStdString()) != decoded.fontsUsed.end());

        // Every font as D6-7 names it, and NOT EMBEDDED.
        const CosObject fonts = file.resolved(file.resolved(form.get("Resources")).get("Font"));
        for (const CosObject::Entry& entry : fonts.entries()) {
            const CosObject font = file.resolved(entry.value);
            const std::optional<TypedFont> face = core::typedFontByResource(QString::fromStdString(entry.key));
            REQUIRE(face);
            const core::TypedFontSpec& spec = core::typedFontSpec(*face);
            CHECK(font.get("BaseFont").text() == spec.baseFont);
            CHECK(font.get("Encoding").text() == spec.encoding);
            if (*face == TypedFont::Helvetica) {
                CHECK(font.get("Subtype").text() == "Type1");
                CHECK_FALSE(font.has("FontDescriptor"));
                CHECK(font.get("Widths").items().size() == 224u);
            } else {
                CHECK(font.get("Subtype").text() == "Type0");
                const CosObject cid = file.resolved(font.get("DescendantFonts").items().front());
                CHECK(cid.get("Subtype").text() == "CIDFontType0");
                CHECK(file.resolved(cid.get("CIDSystemInfo")).get("Ordering").text() == spec.ordering);
                CHECK(cid.get("FontDescriptor").isReference());   // ISO 32000-1 Table 117: indirect
                const CosObject descriptor = file.resolved(cid.get("FontDescriptor"));
                for (const char* embedded : {"FontFile", "FontFile2", "FontFile3"}) CHECK_FALSE(descriptor.has(embedded));
            }
        }
    }
}

TEST_CASE("free text in Chinese Japanese and Korean is set in an embedded face that /DA names and no predefined collection is written",
          "[annotfreetext][8c-A-22]")
{
    // Stage 8c T6 (Q2, D8c-7): tests/fonts' faces lent under the table's families. WHAT IT DOES NOT COVER (convention 19):
    // the text the embedded glyphs give back, which this file's decoder cannot read from glyph ids -- PDFium reads it back
    // in `tests/render/tst_typedcomments.cpp` (A-20, A-22), with this machine's faces.
    const tests::LentTypedFaces lent;
    struct Typed {
        QString text;
        TypedFont han;
        const char* primary;   // the resource `/DA` must name
    };
    const std::vector<Typed> cases{
        {QStringLiteral("繁體中文"), TypedFont::Traditional, "RPMicrosoftJhengHei"},
        {QStringLiteral("简体中文"), TypedFont::Simplified, "RPMicrosoftYaHei"},
        {QStringLiteral("あいうの漢字\nand English"), TypedFont::Traditional, "RPYuGothic"},
        {QStringLiteral("한국어 텍스트"), TypedFont::Simplified, "RPMalgunGothic"},
        {QStringLiteral("English 中文 first"), TypedFont::Simplified, "RPMicrosoftYaHei"},
    };
    auto session = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(session);
    std::vector<Annotation> made;
    double y = 800;
    for (const Typed& t : cases) {
        made.push_back(typed(FreeTextKind::Box, t.text, core::PdfPoint{300, y}, t.han));
        y -= 80;
    }
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(made)));
    ReadBack file(save(*session, QStringLiteral("S8cT6-freetext-cjk.pdf")));

    for (std::size_t i = 0; i < cases.size(); ++i) {
        INFO("case " << i << ": " << cases[i].text.toStdString());
        const auto da = core::DefaultAppearance::parse(file.withNm(made[i].nm)->defaultAppearance);
        REQUIRE(da);
        CHECK(da->font.toStdString() == cases[i].primary);
        // The language comes back from /DA's family, so a redraw keeps the forms.
        CHECK(core::freeTextStyle(*file.withNm(made[i].nm)).han == core::hanOfFamily(*core::embeddedFamilyByResource(da->font)));

        const CosObject dictionary = file.dictionaryOf(made[i].nm);
        const CosObject form = file.resolved(dictionary.get("AP").get("N"));
        REQUIRE(form.isStream());
        const CosObject fonts = file.resolved(file.resolved(form.get("Resources")).get("Font"));
        bool named = false;
        for (const CosObject::Entry& entry : fonts.entries()) {
            INFO("font " << entry.key);
            const CosObject font = file.resolved(entry.value);
            named = named || entry.key == cases[i].primary;
            if (entry.key == "Helv") {
                CHECK(font.get("Subtype").text() == "Type1");
                continue;
            }
            // NO predefined collection: every other font is a Type0 over a CIDFontType2 with its program embedded.
            CHECK_FALSE(core::typedFontByResource(QString::fromStdString(entry.key)));
            CHECK(core::embeddedFamilyByResource(QString::fromStdString(entry.key)));
            CHECK(font.get("Subtype").text() == "Type0");
            CHECK(font.get("Encoding").text() == "Identity-H");
            const CosObject cid = file.resolved(font.get("DescendantFonts").items().front());
            CHECK(cid.get("Subtype").text() == "CIDFontType2");
            CHECK(file.resolved(cid.get("FontDescriptor")).has("FontFile2"));
            CHECK(font.has("ToUnicode"));
        }
        CHECK(named);
    }
}

// The glyphs an appearance draws in its embedded faces: every `<hex>` inside a `[...] TJ` array, two bytes a glyph
// (Identity-H). Read from the builder's own content, uncompressed.
std::size_t embeddedGlyphs(const std::string& content)
{
    std::size_t glyphs = 0;
    for (std::size_t at = content.find('['); at != std::string::npos; at = content.find('[', at + 1)) {
        const std::size_t end = content.find("] TJ", at);
        if (end == std::string::npos) break;
        const std::string array = content.substr(at, end - at);
        for (std::size_t open = array.find('<'); open != std::string::npos; open = array.find('<', open + 1)) {
            const std::size_t close = array.find('>', open);
            glyphs += (close - open - 1) / 4;
        }
        at = end;
    }
    return glyphs;
}

TEST_CASE("typed text in every script is accepted and a character in no face is still refused by name",
          "[annotfreetext][8c-A-23]")
{
    // tests/fonts' faces lent under the table's families (Q1). WHAT IT DOES NOT COVER (convention 19): this machine's
    // faces -- U+1F970 is in none of them either, measured at T2 (`Stage8c-Scripts-Testing-Guide.md` A-10) -- and the
    // editor, whose three ways in are `tests/ui/tst_annottools.cpp`'s half of A-23.
    const tests::LentTypedFaces lent;
    for (const QString& text : {QStringLiteral("Привет, мир"), QStringLiteral("مرحبا بالعالم"), QStringLiteral("नमस्ते दुनिया"),
                                QStringLiteral("สวัสดีชาวโลก"), QStringLiteral("中文 and English")}) {
        INFO(text.toStdString());
        CHECK_FALSE(core::firstRefusedCharacter(text, core::TypedFaces::Embedded));
        Annotation box = typed(FreeTextKind::Box, QStringLiteral("x"), core::PdfPoint{100, 700});
        box.contents = text;
        CHECK(core::fittedFreeText(box, TypedFont::Simplified));
    }

    // THE CONTROL: U+1F970 is in no face, so it is refused, by name, in a box, in a stamp's author and in a paste's text.
    const QString face = QStringLiteral("ok \U0001F970 here");
    CHECK(core::firstRefusedCharacter(face, core::TypedFaces::Embedded) == std::optional<char32_t>(0x1F970));
    Annotation box = typed(FreeTextKind::Box, QStringLiteral("x"), core::PdfPoint{100, 700});
    box.contents = face;
    const auto refused = core::fittedFreeText(box, TypedFont::Simplified);
    REQUIRE_FALSE(refused);
    CHECK(keyOf(refused.error()) == "error.edit.typedCharacterRefused");
    CHECK(refused.error().context.contains(QStringLiteral("1F970")));
    const auto stamp = core::newDynamicStamp(QStringLiteral("DynamicApproved"), 0, core::PdfPoint{300, 400}, face, kNow, 0);
    REQUIRE_FALSE(stamp);
    CHECK(keyOf(stamp.error()) == "error.edit.typedCharacterRefused");
    // ... and a stamp whose author is in Cyrillic is made.
    CHECK(core::newDynamicStamp(QStringLiteral("DynamicApproved"), 0, core::PdfPoint{300, 400}, QStringLiteral("Зоя Мюллер"), kNow, 0));
}

TEST_CASE("a Cyrillic comment added undone redone and replayed draws the same appearance and reads back as typed",
          "[annotfreetext][8c-A-24][recovery]")
{
    const tests::LentTypedFaces lent;
    const QString text = QStringLiteral("Привет, мир — комментарий в рамке");
    auto session = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(session);
    QTemporaryDir root;
    REQUIRE(root.isValid());
    auto recovery = core::RecoveryJournal::open(root.path(), session->path, session->journal->document().id(),
                                                &session->durableFiles);
    REQUIRE(recovery->isRecoverable());
    session->journal->setRecorder(recovery.get());

    const Annotation made = typed(FreeTextKind::Box, text, core::PdfPoint{300, 780});
    auto appearance = pdf::ops::AppearanceStreamBuilder::normal(made);
    REQUIRE(appearance);
    const std::string drawn = appearance.value().data;
    // Its glyph count: every glyph the shaper gave the embedded face is drawn -- at least the 26 letters (no ligature
    // in Cyrillic); whether a space between them goes with the Cyrillic run is the shaper's itemization.
    auto layout = core::layoutTypedText(text, 12.0, std::nullopt, TypedFont::Simplified, core::TypedFaces::Embedded);
    REQUIRE(layout);
    std::size_t shaped = 0;
    for (const core::TypedLine& line : layout.value().lines)
        for (const core::TypedRun& run : line.runs)
            if (run.embedded()) shaped += line.paragraph->lines[static_cast<std::size_t>(line.shapedLine)].runs[static_cast<std::size_t>(run.shaped)].glyphs.size();
    CHECK(shaped >= 26);
    CHECK(embeddedGlyphs(drawn) == shaped);
    CHECK(drawn.find("/RPSegoeUI ") != std::string::npos);

    auto before = pdf::ops::RevisionWriter::compose(*session->sink(), false);
    REQUIRE(before);
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(std::vector<Annotation>{made})));
    auto added = pdf::ops::RevisionWriter::compose(*session->sink(), false);
    REQUIRE(added);
    REQUIRE(session->journal->undo());
    auto undone = pdf::ops::RevisionWriter::compose(*session->sink(), false);
    REQUIRE(undone);
    CHECK(tests::sha256(undone.value().bytes) == tests::sha256(before.value().bytes));
    REQUIRE(session->journal->redo());
    auto redone = pdf::ops::RevisionWriter::compose(*session->sink(), false);
    REQUIRE(redone);
    CHECK(tests::sha256(redone.value().bytes) == tests::sha256(added.value().bytes));
    recovery.reset();
    session->journal->setRecorder(nullptr);

    // REPLAYED from the recovery journal into a fresh copy: the same bytes.
    const auto candidates = core::RecoveryJournal::discover(root.path());
    REQUIRE(candidates.size() == 1);
    auto fresh = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(fresh);
    auto report = core::RecoveryJournal::replay(candidates.front().directory, *fresh->journal);
    REQUIRE(report);
    CHECK_FALSE(report.value().stoppedAtStep.has_value());
    auto replayed = pdf::ops::RevisionWriter::compose(*fresh->sink(), false);
    REQUIRE(replayed);
    CHECK(tests::sha256(replayed.value().bytes) == tests::sha256(added.value().bytes));

    // SAVED AND REOPENED: read back as typed, the appearance's font the embedded face.
    ReadBack file(save(*session, QStringLiteral("S8cT6-freetext-cyrillic.pdf")));
    const Annotation* back = file.withNm(made.nm);
    REQUIRE(back != nullptr);
    CHECK(back->contents == text);
    CHECK(back->defaultAppearance == made.defaultAppearance);
    const CosObject form = file.resolved(file.dictionaryOf(made.nm).get("AP").get("N"));
    const CosObject fonts = file.resolved(file.resolved(form.get("Resources")).get("Font"));
    const CosObject* segoe = fonts.find("RPSegoeUI");
    REQUIRE(segoe != nullptr);
    CHECK(file.resolved(*segoe).get("Subtype").text() == "Type0");
}

TEST_CASE("a character no face can show reaches no file and is refused by name", "[annotfreetext][A-56]")
{
    auto session = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(session);
    // Made directly -- not through the fitting, which would refuse it first -- so the SINK is what refuses. Stage 8c T6:
    // Greek and Hebrew are refused HERE because no face is lent in this case (`core::setTypedTextFaces`); with faces lent
    // they are drawn, and what is refused then is a character in none -- Stage 8c guide A-23's (D8c-8).
    Annotation greek = core::newAnnotation(AnnotationSubtype::FreeText, 0, kAuthor, kNow);
    greek.rect = core::PdfRect{core::PdfPoint{100, 600}, core::PdfSize{200, 40}};
    greek.defaultAppearance = QStringLiteral("/Helv 12 Tf 0 g");
    greek.contents = QStringLiteral("Ελληνικά");
    const core::Status refused = session->journal->run(std::make_unique<AddAnnotationCommand>(std::vector<Annotation>{greek}));
    REQUIRE_FALSE(refused);
    CHECK(session->journal->position() == 0);
    auto delta = session->sink()->delta();
    REQUIRE(delta);
    CHECK(delta.value().isEmpty());

    // And an edit to a box that holds it: refused by key, the character named, nothing changed.
    const Annotation box = typed(FreeTextKind::Box, QStringLiteral("Latin"), core::PdfPoint{300, 700});
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(std::vector<Annotation>{box})));
    Annotation hebrew = box;
    hebrew.contents = QStringLiteral("Latin שלום");
    REQUIRE_FALSE(session->journal->run(std::make_unique<core::EditAnnotationCommand>(std::vector<Annotation>{hebrew})));
    const core::AnnotationStore& store = session->journal->document().annotations();
    CHECK(store.at(*store.find(box.id)).contents == QStringLiteral("Latin"));
    // The builder says why, by name.
    auto built = pdf::ops::AppearanceStreamBuilder::normal(hebrew);
    REQUIRE_FALSE(built);
    CHECK(keyOf(built.error()) == "error.edit.typedCharacterRefused");
    CHECK(built.error().context == core::describeCharacter(0x05E9));
}

TEST_CASE("free text in a face this build does not draw is refused and never set in another", "[annotfreetext][D6-7]")
{
    Annotation courier = core::newAnnotation(AnnotationSubtype::FreeText, 0, kAuthor, kNow);
    courier.rect = core::PdfRect{core::PdfPoint{100, 600}, core::PdfSize{200, 40}};
    courier.defaultAppearance = QStringLiteral("/Cour 10 Tf 0 g");
    courier.contents = QStringLiteral("Monospaced");
    auto built = pdf::ops::AppearanceStreamBuilder::normal(courier);
    REQUIRE_FALSE(built);
    CHECK(keyOf(built.error()) == "error.pdf.appearanceUnsupported");
    // A callout ending ISO does not name is refused likewise. (Since T8 every one it does name is drawn: a
    // Diamond, which T7 refused, is drawn -- `tst_annotdrawing`'s endings case.)
    Annotation wavy = typed(FreeTextKind::Callout, QStringLiteral("Here"), core::PdfPoint{300, 700});
    wavy.lineEndings = {QStringLiteral("Wavy")};
    auto ending = pdf::ops::AppearanceStreamBuilder::normal(wavy);
    REQUIRE_FALSE(ending);
    CHECK(keyOf(ending.error()) == "error.pdf.appearanceUnsupported");
    Annotation diamond = wavy;
    diamond.lineEndings = {QStringLiteral("Diamond")};
    CHECK(pdf::ops::AppearanceStreamBuilder::normal(diamond));
}

TEST_CASE("text on a turned page is set upright in its frame and one Helvetica serves ten comments", "[annotfreetext][D6-34]")
{
    // At /Rotate 90 the frame maps its x axis onto the page's +y: the appearance concatenates exactly that.
    const Annotation turned = typed(FreeTextKind::Box, QStringLiteral("Upright"), core::PdfPoint{300, 400},
                                    TypedFont::Simplified, 90);
    pdf::ops::CollectedAppearanceObjects objects;
    auto built = pdf::ops::AppearanceStreamBuilder::normal(turned, objects);
    REQUIRE(built);
    const auto frame = core::freeTextFrame(turned);
    REQUIRE(frame);
    const std::string expected = "0 1 -1 0 " + pdf::cos::ContentStreamBuilder::number(frame->box.right()) + " "
                                 + pdf::cos::ContentStreamBuilder::number(frame->box.bottom()) + " cm";
    CHECK(built.value().data.find(expected) != std::string::npos);
    CHECK(pdf::cos::ContentStreamBuilder::check(built.value().data));

    // Ten comments in one compose write ONE Helvetica.
    auto session = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(session);
    std::vector<Annotation> ten;
    for (int i = 0; i < 10; ++i) ten.push_back(typed(FreeTextKind::Typewriter, QStringLiteral("Line %1").arg(i), core::PdfPoint{40, 700.0 - 20 * i}));
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(ten)));
    ReadBack file(save(*session, QStringLiteral("S6T7-freetext-ten.pdf")));
    std::set<long long> helvetica;
    for (const Annotation& a : ten) {
        const CosObject form = file.resolved(file.dictionaryOf(a.nm).get("AP").get("N"));
        const CosObject resources = file.resolved(form.get("Resources"));
        const CosObject fonts = file.resolved(resources.get("Font"));
        const CosObject* font = fonts.find("Helv");
        REQUIRE(font != nullptr);
        REQUIRE(font->isReference());
        helvetica.insert(font->reference().number);
    }
    CHECK(helvetica.size() == 1u);
}

// ==========================================================================================
// What T7 added beside the three kinds
// ==========================================================================================

TEST_CASE("a text object holds no graphics state save and the builder writes text that passes the re-read", "[annotfreetext][D6-6]")
{
    CHECK(pdf::cos::ContentStreamBuilder::check("BT /F 12 Tf 1 0 0 1 10 10 Tm <41> Tj ET"));
    for (const char* nested : {"BT q ET Q", "q BT Q ET", "BT /F 12 Tf q Q ET"}) {
        INFO(nested);
        const core::Status checked = pdf::cos::ContentStreamBuilder::check(nested);
        REQUIRE_FALSE(checked);
        CHECK(keyOf(checked.error()) == "error.pdf.contentStreamInvalid");
    }
    pdf::cos::ContentStreamBuilder text;
    text.save().beginText().font("Helv", 12).textMatrix(1, 0, 0, 1, 10, 20).showText(std::string("(A)\\", 4)).endText().restore();
    CHECK(text.bytes() == "q\nBT\n/Helv 12 Tf\n1 0 0 1 10 20 Tm\n<2841295C> Tj\nET\nQ\n");
    CHECK(pdf::cos::ContentStreamBuilder::check(text.bytes()));
}

TEST_CASE("a recoloured free text's text takes the colour and is redrawn in it", "[annotfreetext][A-26]")
{
    auto session = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(session);
    const Annotation box = typed(FreeTextKind::Box, QStringLiteral("Recolour me"), core::PdfPoint{300, 780});
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(std::vector<Annotation>{box})));
    core::AnnotationAppearance blue;
    blue.color = std::vector<double>{0.0, 0.0, 1.0};
    REQUIRE(session->journal->run(std::make_unique<core::SetAnnotationAppearanceCommand>(std::vector<core::AnnotationId>{box.id}, blue, kNow)));
    ReadBack file(save(*session, QStringLiteral("S6T7-freetext-recoloured.pdf")));
    const Annotation* read = file.withNm(box.nm);
    REQUIRE(read != nullptr);
    CHECK(read->color == std::vector<double>{0.0, 0.0, 1.0});
    const auto da = core::DefaultAppearance::parse(read->defaultAppearance);
    REQUIRE(da);
    CHECK(da->colour == std::vector<double>{0.0, 0.0, 1.0});
    CHECK(da->font == QStringLiteral("Helv"));   // only the colour moved
    const CosObject form = file.resolved(file.dictionaryOf(box.nm).get("AP").get("N"));
    const std::string stream(form.rawStreamData(file.table->source()));
    CHECK(stream.find("BT\n0 0 1 rg") != std::string::npos);   // the text is filled blue
}

TEST_CASE("free text's alignment is written and read back and centres each line", "[annotfreetext][A-32]")
{
    auto session = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(session);
    Annotation centred = typed(FreeTextKind::Box, QStringLiteral("Centred"), core::PdfPoint{300, 780});
    centred.justification = 1;
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(std::vector<Annotation>{centred})));
    ReadBack file(save(*session, QStringLiteral("S6T7-freetext-centred.pdf")));
    const Annotation* read = file.withNm(centred.nm);
    REQUIRE(read != nullptr);
    CHECK(read->justification == 1);
    // Its one line starts where a centred line does: the frame's inset plus half the room the text leaves.
    const auto frame = core::freeTextFrame(centred);
    REQUIRE(frame);
    const core::Result<core::TypedLayout> layout =
        core::layoutTypedText(centred.contents, 12.0, frame->width - 2 * frame->inset, TypedFont::Simplified);
    REQUIRE(layout);
    const double x = frame->inset + (frame->width - 2 * frame->inset - layout.value().lines.front().width) / 2.0;
    const CosObject form = file.resolved(file.dictionaryOf(centred.nm).get("AP").get("N"));
    const std::string stream(form.rawStreamData(file.table->source()));
    CHECK(stream.find("1 0 0 1 " + pdf::cos::ContentStreamBuilder::number(x) + " ") != std::string::npos);
}

TEST_CASE("free text's alignment travels in a journal line and only as left centred or right", "[annotfreetext][A-29]")
{
    Annotation centred = typed(FreeTextKind::Box, QStringLiteral("Centred"), core::PdfPoint{300, 780});
    centred.justification = 1;
    const QJsonObject json = centred.toJson();
    CHECK(json.value(QStringLiteral("justification")).toInt() == 1);
    const core::Result<Annotation> back = Annotation::fromJson(json);
    REQUIRE(back);
    // The field itself; the whole annotation's identity under JSON is A-20's, over rectangles a double holds
    // exactly -- a fitted box's `bottom + height` comes back an ulp from its `top`, which is the model's
    // origin-and-size form and not this field.
    CHECK(back.value().justification == 1);
    CHECK(back.value().nm == centred.nm);
    // Left, the default, is written as nothing.
    centred.justification = 0;
    CHECK_FALSE(centred.toJson().contains(QStringLiteral("justification")));
    QJsonObject hostile = json;
    hostile.insert(QStringLiteral("justification"), 7);
    CHECK_FALSE(Annotation::fromJson(hostile));
}

// ==========================================================================================
// Stage 8c guide A-37 / I-04 -- free text's colours as Acrobat reads them
// ==========================================================================================

namespace {

std::optional<std::vector<double>> colour(std::initializer_list<double> values)
{
    return std::vector<double>(values);
}

std::vector<double> numbersOf(const CosObject& array)
{
    std::vector<double> out;
    for (const CosObject& item : array.items()) out.push_back(item.numberValue());
    return out;
}

QString daOf(const CosObject& dictionary)
{
    return pdf::ops::EmbeddedFileReader::decodeTextString(dictionary.get("DA").text());
}

} // namespace

TEST_CASE("free text keeps its fill in C and its line colour in DA as Acrobat reads them", "[annotfreetext][8c][8c-A-37]")
{
    // Stage 8c guide I-04 (M-01, 2026-12-25): Acrobat redraws a free text it edits from the dictionary, reading `/C` as
    // its FILL and `/DA`'s stroke colour as its border -- and RawPage's `/C`, the line colour, filled the box with it.
    // WHAT IT DOES NOT COVER (convention 19): Acrobat itself -- whether it draws what these keys say is M-01's step 3.
    auto session = tests::openCopy("ordinary/text-a4.pdf");
    REQUIRE(session);
    const Annotation plain = typed(FreeTextKind::Box, QStringLiteral("A red box"), core::PdfPoint{72, 760});
    Annotation filled = typed(FreeTextKind::Box, QStringLiteral("A filled box"), core::PdfPoint{72, 660});
    filled.interiorColor = {1.0, 1.0, 0.0};
    const Annotation callout = typed(FreeTextKind::Callout, QStringLiteral("A callout"), core::PdfPoint{330, 760});
    const Annotation typewriter = typed(FreeTextKind::Typewriter, QStringLiteral("Typewriter"), core::PdfPoint{330, 600});
    REQUIRE(session->journal->run(std::make_unique<AddAnnotationCommand>(std::vector<Annotation>{plain, filled, callout, typewriter})));
    ReadBack file(save(*session, QStringLiteral("S8c-I04-colours.pdf")));

    // THE FILE: `/C` only for a fill, never `/IC`, and the line colour as `/DA`'s stroke colour.
    for (const Annotation* a : {&plain, &callout, &typewriter}) {
        INFO(a->contents.toStdString());
        const CosObject d = file.dictionaryOf(a->nm);
        CHECK_FALSE(d.has("C"));
        CHECK_FALSE(d.has("IC"));
        CHECK(core::strokeColourOf(daOf(d)) == colour({1.0, 0.0, 0.0}));
        // The text's colour is where it was: `/DA`'s fill colour.
        CHECK(core::DefaultAppearance::parse(daOf(d))->colour == std::vector<double>{1.0, 0.0, 0.0});
    }
    const CosObject f = file.dictionaryOf(filled.nm);
    REQUIRE(f.has("C"));
    CHECK(numbersOf(f.get("C")) == std::vector<double>{1.0, 1.0, 0.0});
    CHECK_FALSE(f.has("IC"));
    CHECK(core::strokeColourOf(daOf(f)) == colour({1.0, 0.0, 0.0}));

    // READ BACK: the model as it was made -- line colour, fill and `/DA` -- for each.
    for (const Annotation* a : std::initializer_list<const Annotation*>{&plain, &filled, &callout, &typewriter}) {
        INFO(a->contents.toStdString());
        const Annotation* back = file.withNm(a->nm);
        REQUIRE(back != nullptr);
        CHECK(back->color == a->color);
        CHECK(back->interiorColor == a->interiorColor);
        CHECK(back->defaultAppearance == a->defaultAppearance);
    }

    // ACROBAT'S OWN, as its rewrite in M-01 wrote one: `/C` the fill, `/DA` naming the border's colour first.
    Annotation acrobat = core::newAnnotation(AnnotationSubtype::FreeText, 0, kAuthor, kNow);
    acrobat.color = {1.0, 1.0, 0.0};
    acrobat.defaultAppearance = QStringLiteral("0 G 0 0 0 rg 0 Tc 0 Tw 100 Tz 0 TL 0 Ts 0 Tr /Helv 12 Tf");
    core::freeTextFromFileForm(acrobat);
    CHECK(acrobat.color == std::vector<double>{0.0});
    CHECK(acrobat.interiorColor == std::vector<double>{1.0, 1.0, 0.0});
    CHECK(acrobat.defaultAppearance.toStdString() == "0 0 0 rg 0 Tc 0 Tw 100 Tz 0 TL 0 Ts 0 Tr /Helv 12 Tf");

    // THE CONTROL (convention 22): one written BEFORE -- RawPage's from Stage 6 to 8c, no stroke colour in `/DA` -- keeps
    // `/C` as its line colour, so a comment that drew with no fill is not read as filled.
    Annotation before = core::newAnnotation(AnnotationSubtype::FreeText, 0, kAuthor, kNow);
    before.color = {0.0, 0.0, 0.0};
    before.defaultAppearance = QStringLiteral("/Helv 12 Tf 0 0 0 rg");
    before.contents = QStringLiteral("Written before");
    Annotation asRead = before;
    core::freeTextFromFileForm(asRead);
    CHECK(asRead.color == before.color);
    CHECK(asRead.interiorColor.empty());
    CHECK(asRead.defaultAppearance == before.defaultAppearance);

    // AN EDIT REWRITES IT in Acrobat's form -- the stale `/C` goes -- and an edit that changes nothing leaves it (D6-5).
    const CosObject onDisk = CosObject::makeDictionary({
        {"Type", CosObject::makeName("Annot")},
        {"Subtype", CosObject::makeName("FreeText")},
        {"C", CosObject::makeArray({CosObject::makeReal(0.0), CosObject::makeReal(0.0), CosObject::makeReal(0.0)})},
        {"DA", CosObject::makeString("/Helv 12 Tf 0 0 0 rg")},
        {"Contents", CosObject::makeString("Written before")},
    });
    const pdf::ops::ReferenceResolver none = [](const core::AnnotationId&) { return std::optional<pdf::cos::CosRef>(); };
    CHECK(pdf::ops::AnnotationOps::editedDictionary(onDisk, asRead, asRead, none) == onDisk);
    Annotation retyped = asRead;
    retyped.contents = QStringLiteral("Edited");
    const CosObject edited = pdf::ops::AnnotationOps::editedDictionary(onDisk, asRead, retyped, none);
    CHECK_FALSE(edited.has("C"));
    CHECK(core::strokeColourOf(daOf(edited)) == colour({0.0, 0.0, 0.0}));

    // XFDF, whose `color` is `/C`: the fill there too, and the line colour in `<defaultappearance>`; read back whole.
    core::Fdf exchange;
    exchange.annotations = {filled};
    const QByteArray xml = core::XfdfCodec::write(exchange);
    INFO(xml.toStdString());
    CHECK(xml.contains("color=\"#FFFF00\""));
    CHECK_FALSE(xml.contains("interior-color"));
    CHECK(xml.contains(" 1 0 0 RG</defaultappearance>"));
    core::Result<core::Fdf> back = core::XfdfCodec::read(xml);
    REQUIRE(back);
    REQUIRE(back.value().annotations.size() == 1);
    CHECK(back.value().annotations.front().color == filled.color);
    CHECK(back.value().annotations.front().interiorColor == filled.interiorColor);
    CHECK(back.value().annotations.front().defaultAppearance == filled.defaultAppearance);
}
