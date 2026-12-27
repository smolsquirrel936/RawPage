// tst_formpipeline -- Stage 9 T3, guide case A-16 (`Stage9-Forms-Testing-Guide.md` §5.3): `fuzz_form_pipeline`'s
// body (`tests/fuzz/FormPipelineFuzzBody.h`) replayed on Windows on every `ctest` run, as `tst_annotstore` replays
// the annotation body -- over every corpus file (the forms, `malformed/` and the rest), and over 400 inputs made by
// damaging the forms corpus at fixed seeds, so a finding reproduces byte for byte.
//
// WHAT IT DOES NOT COVER (convention 19): coverage-guided search, which is libFuzzer's on the Linux runner; and
// sanitizers, which `portable-asan` runs over this same suite. A green replay says the body holds over these
// inputs, never that no input breaks it.

#include <catch2/catch_test_macros.hpp>

#include "tests/fuzz/FormPipelineFuzzBody.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>

#include <cstdio>
#include <random>

using namespace rawpage;

namespace {

QByteArray corpusBytes(const QString& relative)
{
    QFile file(QStringLiteral(RAWPAGE_CORPUS_DIR) + QLatin1Char('/') + relative);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

fuzz::FormVerdict run(const QByteArray& bytes)
{
    return fuzz::formPipelineFuzzOnce(reinterpret_cast<const std::uint8_t*>(bytes.constData()),
                                      static_cast<std::size_t>(bytes.size()));
}

} // namespace

TEST_CASE("the form fuzz body holds its invariants over every corpus file", "[formpipeline][fuzz][9][9-A-16]")
{
    int files = 0;
    int read = 0;
    std::size_t fields = 0;
    std::size_t widgets = 0;
    QDirIterator walk(QStringLiteral(RAWPAGE_CORPUS_DIR), {QStringLiteral("*.pdf")}, QDir::Files, QDirIterator::Subdirectories);
    while (walk.hasNext()) {
        QFile file(walk.next());
        REQUIRE(file.open(QIODevice::ReadOnly));
        const fuzz::FormVerdict verdict = run(file.readAll());
        INFO(file.fileName().toStdString() << ": " << verdict.failure);
        CHECK(verdict.ok);
        ++files;
        read += verdict.read ? 1 : 0;
        fields += verdict.fields;
        widgets += verdict.widgets;
    }
    std::printf("A-16 replay: %d corpus files, %d walked, %zu fields and %zu widgets through the body\n", files, read, fields,
                widgets);
    CHECK(files >= 236);   // the corpus's PDFs on 2026-12-28; its other files are FDF, XFDF, fonts and data
    CHECK(fields > 700);   // A-11's 758 are among them: the body is not replayed over nothing
}

TEST_CASE("the form fuzz body holds its invariants over 400 damaged forms", "[formpipeline][fuzz][9][9-A-16]")
{
    std::vector<QByteArray> forms;
    QDirIterator walk(QStringLiteral(RAWPAGE_CORPUS_DIR "/forms"), {QStringLiteral("*.pdf")}, QDir::Files);
    while (walk.hasNext()) {
        QFile file(walk.next());
        REQUIRE(file.open(QIODevice::ReadOnly));
        forms.push_back(file.readAll());
    }
    REQUIRE(forms.size() >= 20);
    // Damage aimed where a form is: a few bytes overwritten inside the first `/Kids`, `/T`, `/FT`, `/V` or `/Fields` the
    // file holds after a random offset -- the keys and the numbers next to them -- or anywhere, one time in four.
    static const char* const kTargets[] = {"/Kids", "/T ", "/FT", "/V ", "/Fields", "/Parent", "/Ff", "/Opt", "/AS"};
    std::mt19937 random(20261228);
    int walked = 0;
    std::size_t fields = 0;
    for (int input = 0; input < 400; ++input) {
        QByteArray bytes = forms[random() % forms.size()];
        const int edits = 1 + static_cast<int>(random() % 8);
        for (int e = 0; e < edits; ++e) {
            qsizetype at = static_cast<qsizetype>(random() % static_cast<std::uint32_t>(bytes.size()));
            if (random() % 4 != 0) {
                const qsizetype found = bytes.indexOf(kTargets[random() % std::size(kTargets)], at);
                if (found >= 0) at = found + static_cast<qsizetype>(random() % 12);
            }
            if (at >= bytes.size()) continue;
            static const char kAlphabet[] = "0123456789 []<>/()RKidsTV-.\n";
            bytes[at] = kAlphabet[random() % (sizeof(kAlphabet) - 1)];
        }
        const fuzz::FormVerdict verdict = run(bytes);
        INFO("input " << input << ": " << verdict.failure);
        CHECK(verdict.ok);
        walked += verdict.read ? 1 : 0;
        fields += verdict.fields;
    }
    std::printf("A-16 replay: 400 damaged forms, %d walked, %zu fields through the body\n", walked, fields);
    CHECK(walked > 200);   // the damage leaves most of them readable, so the body is exercised past the parser
}

TEST_CASE("the form fuzz body's invariants fire", "[formpipeline][fuzz][9][9-A-16]")
{
    // THE CONTROLS, convention 7: a body whose checks never fail passes both replays above. A reader cannot be made to
    // break its invariants from bytes -- that would be a finding -- so each control hands the checks a reading with
    // one fault planted, after the clean reading it was made from passes.
    const QByteArray bytes = corpusBytes(QStringLiteral("forms/hierarchy.pdf"));
    auto sink = pdf::ops::MutationSinkImpl::open(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    REQUIRE(sink);
    const core::FormModel::Reading clean = pdf::ops::FormReader::read(sink.value()->table(), sink.value()->pages());
    const std::size_t pages = sink.value()->pages().pages.size();
    REQUIRE(clean.fields.size() > 3);
    REQUIRE_FALSE(fuzz::checkFormReading(clean, pages).has_value());

    const auto fails = [pages](const core::FormModel::Reading& reading, const std::string& why) {
        const std::optional<std::string> failure = fuzz::checkFormReading(reading, pages);
        INFO(why);
        REQUIRE(failure.has_value());
        CHECK(*failure == why);
    };
    core::FormModel::Reading planted = clean;
    planted.pages.front().push_back(core::WidgetRef{planted.fields.size(), 0});
    fails(planted, "a listing that names no widget");

    planted = clean;
    planted.pages.front().push_back(planted.pages.front().front());
    fails(planted, "a page's widgets out of /Annots order");

    planted = clean;
    planted.fields[1].id = planted.fields[0].id;
    fails(planted, "two fields with one identity");

    planted = clean;
    planted.calculationOrder.push_back(core::FieldId::ofObject(999999));
    fails(planted, "a calculation entry that is no field");

    planted = clean;
    planted.fields[1].name = planted.fields[0].name;   // and no DuplicateName note says so
    fails(planted, "two fields with one name and no note");

    planted = clean;
    planted.tabs.pop_back();
    fails(planted, "not one listing and one /Tabs per page");

    planted = clean;
    planted.notes.push_back(core::FormNote{core::FormNoteKind::FieldLimit, -1});
    CHECK_FALSE(fuzz::checkFormReading(planted, pages).has_value());   // noted, and refused by key: no finding

    // AGREEMENT's facts are not vacuous: the model's own image agrees, and the same image with one name changed does not.
    const core::FormModel model = core::FormModel::fromReading(clean);
    std::vector<core::FormFieldFact> facts = fuzz::selfFacts(model);
    REQUIRE(facts.size() > 3);
    CHECK(model.assess(facts));
    facts.front().name += QStringLiteral("x");
    CHECK_FALSE(model.assess(facts));
}
