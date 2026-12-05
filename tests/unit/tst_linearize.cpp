// tst_linearize -- Stage 8 T4 (`Stage8-SaveExport-Plan.md` §6, D8-4, D8-5): the copy writers over the corpus, by the
// first-party reader. Guide cases A-24 (its structure half), A-26 and A-27's files (`Stage8-SaveExport-Testing-Guide.md`
// §5.6).
//
// Every corpus file the first-party reader opens (`corpus/encrypted/` aside, which it declines) is written six ways --
// packed, renumbered, both, at version 1.4, linearized, linearized and packed -- and each copy is held to its source by
// `tests/unit/CopyCheck.h`, whose walk and remap are its own. Every copy is kept in `written/` for the portable-asan job:
// `qpdf --check` over all of them, and `--check-linearization` over the linearized ones (A-27), each named after its
// source where that source is damaged on purpose, so a failure qpdf has for the source too is told apart (I-13).
//
// WHAT IT DOES NOT COVER (convention 19): pixels -- `tests/render/tst_copyengine.cpp` draws every page of each copy
// against its source; the hint tables, which only qpdf reads; the product's pipeline around the writers -- passes,
// verify from the path, the replace -- which is `tst_rewriter`'s.

#include <catch2/catch_test_macros.hpp>

#include "CopyCheck.h"
#include "SaveSession.h"
#include "pdf/cos/FullWriter.h"
#include "pdf/cos/Linearizer.h"
#include "pdf/cos/WritePlan.h"
#include "pdf/cos/XrefRepair.h"

#include <QDir>
#include <QFile>

#include <filesystem>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace rawpage;

namespace {

struct Kind {
    const char* name;
    pdf::cos::WriteOptions options;
    bool linearize;
};

const std::vector<Kind>& kinds()
{
    static const std::vector<Kind> all{
        {"packed", {true, false, 0}, false},
        {"renumbered", {false, true, 0}, false},
        {"packed-renumbered", {true, true, 0}, false},
        {"v14", {false, false, 14}, false},
        {"linearized", {false, false, 0}, true},
        {"linearized-packed", {true, false, 0}, true},
    };
    return all;
}

std::vector<std::string> sweepFiles()
{
    namespace fs = std::filesystem;
    std::vector<std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(RAWPAGE_CORPUS_DIR)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".pdf") continue;
        const std::string relative = fs::relative(entry.path(), RAWPAGE_CORPUS_DIR).generic_string();
        if (relative.rfind("encrypted/", 0) == 0) continue;
        files.push_back(relative);
    }
    std::sort(files.begin(), files.end());
    return files;
}

core::Result<pdf::cos::FullRewrite> writeKind(const Kind& kind, std::string_view source, pdf::cos::XrefTable& table)
{
    return kind.linearize ? pdf::cos::Linearizer::write(source, table, kind.options)
                          : pdf::cos::FullWriter::rewrite(source, table, kind.options);
}

// `written/copy-<kind>-<n>.pdf`, or `copy-<kind>-<folder>-<name>` for a file damaged on purpose (the header).
std::string keptName(const Kind& kind, const std::string& relative, int index)
{
    const std::string folder = relative.substr(0, relative.rfind('/'));
    if (folder == "malformed" || folder == "export")
        return std::string("copy-") + kind.name + "-" + folder + "-" + relative.substr(folder.size() + 1);
    return std::string("copy-") + kind.name + "-" + std::to_string(index) + ".pdf";
}

void keep(const std::string& name, const std::string& bytes)
{
    const QString dir = QStringLiteral(RAWPAGE_WRITTEN_DIR);
    QDir().mkpath(dir);
    QFile file(QDir(dir).filePath(QString::fromStdString(name)));
    INFO("kept for qpdf: " << name);
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(file.write(bytes.data(), static_cast<qint64>(bytes.size())) == static_cast<qint64>(bytes.size()));
}

std::string keyOf(const core::Error& error)
{
    return QString(error.messageKey).toStdString() + (error.context.isEmpty() ? "" : " " + error.context.toStdString());
}

} // namespace

// ==========================================================================================
// A-24's structure half, A-26's headers, A-27's files -- every corpus file, every way
// ==========================================================================================

TEST_CASE("linearize every corpus file packed, renumbered, at 1.4 and linearized is its source, object for object",
          "[linearize][A-24][A-27]")
{
    std::map<std::string, int> written;
    std::map<std::string, std::vector<std::string>> refused;   // key -> files
    std::vector<std::string> failures;
    int index = 0;
    int files = 0;
    for (const std::string& relative : sweepFiles()) {
        const QByteArray raw = tests::readAllBytes(tests::corpusFile(relative));
        const std::string source(raw.constData(), static_cast<std::size_t>(raw.size()));
        ++index;
        bool any = false;
        for (const Kind& kind : kinds()) {
            auto opened = pdf::cos::openWithRepair(source);
            if (!opened) break;
            auto made = writeKind(kind, source, opened.value().table);
            if (!made) {
                refused[std::string(kind.name) + ": " + keyOf(made.error())].push_back(relative);
                continue;
            }
            any = true;
            ++written[kind.name];
            const bool packed = kind.options.objectStreams && !made.value().packingWithheld;
            for (const std::string& f :
                 tests::copycheck::compare(source, made.value().bytes, made.value(), {kind.linearize, packed}))
                failures.push_back(relative + " " + kind.name + ": " + f);
            if (kind.options.version == 14) {
                if (made.value().versionWritten && made.value().header != "%PDF-1.4")
                    failures.push_back(relative + " v14: written, and the header is " + made.value().header);
                if (!made.value().versionWritten && made.value().versionNeeds.empty())
                    failures.push_back(relative + " v14: not written, and nothing said why");
                if (made.value().bytes.find("/ObjStm") != std::string::npos || made.value().bytes.find("/XRef") != std::string::npos)
                    failures.push_back(relative + " v14: an object or cross-reference stream at 1.4");
            }
            if (kind.linearize && made.value().linearizedPages <= 0) failures.push_back(relative + " " + kind.name + ": no /N");
            keep(keptName(kind, relative, index), made.value().bytes);
        }
        if (any) ++files;
    }
    std::cout << "linearize: " << files << " files written";
    for (const auto& [kind, count] : written) std::cout << ", " << kind << " " << count;
    std::cout << "; " << failures.size() << " failures; refused:";
    for (const auto& [key, list] : refused) {
        std::cout << " [" << key << ":";
        for (const std::string& f : list) std::cout << " " << f;
        std::cout << "]";
    }
    std::cout << "\n";
    for (const std::string& f : failures) UNSCOPED_INFO(f);
    CHECK(failures.empty());
    CHECK(files > 140);
}
