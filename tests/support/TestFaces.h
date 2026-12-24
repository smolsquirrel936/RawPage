// tests/support/TestFaces.h -- the stand-in font source of the portable suites: `tests/fonts/`' OFL faces lent under
// the family names of `core/text/ScriptFaces`' table. Stage 8c T2 (`Stage8c-Scripts-Plan.md` D8c-3, Q1).
//
// Linux has none of Windows' faces, so a case that walks the table there is handed these, each under the family the
// table names for its script (`tests/fonts/README.md` says which and why). The stand-in answers ONLY the families it
// lends, exactly as the backend does for a request with `exactFamily`: there is no substitute.
//
// What it therefore does NOT cover (convention 19): Windows' own faces -- their `cmap`s, their `fsType`s, the
// resolver's choice of a face within a collection. Those are `tests/render/tst_scriptfaces.cpp`'s, against this
// machine's fonts through the backend's real source.
//
// Needs RAWPAGE_TEST_FONTS_DIR, the folder, defined by the target.

#ifndef RAWPAGE_TESTS_SUPPORT_TESTFACES_H
#define RAWPAGE_TESTS_SUPPORT_TESTFACES_H

#include "core/doc/Rewrite.h"
#include "core/doc/TypedText.h"
#include "core/text/FaceLibrary.h"

#include <QFile>
#include <QString>

#include <map>
#include <memory>
#include <string>

namespace rawpage::tests {

inline QString testFontsDir() { return QStringLiteral(RAWPAGE_TEST_FONTS_DIR); }

inline std::string testFontBytes(const QString& file)
{
    QFile in(testFontsDir() + QLatin1Char('/') + file);
    if (!in.open(QIODevice::ReadOnly)) return {};
    const QByteArray bytes = in.readAll();
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

// family -> the file lent under it
using Lending = std::map<QString, QString>;

// The table's FIRST family for each script `tests/fonts/` has a face for.
inline Lending tableLending()
{
    return {
        {QStringLiteral("Segoe UI"), QStringLiteral("RawPageTestSans-Regular.ttf")},
        {QStringLiteral("Nirmala UI"), QStringLiteral("NotoSansDevanagari-Regular.ttf")},
        {QStringLiteral("Leelawadee UI"), QStringLiteral("NotoSansThai-Regular.ttf")},
        {QStringLiteral("Microsoft YaHei"), QStringLiteral("RawPageTestCJKSC-Regular.ttf")},
        {QStringLiteral("Microsoft JhengHei"), QStringLiteral("RawPageTestCJKTC-Regular.ttf")},
        {QStringLiteral("Yu Gothic"), QStringLiteral("RawPageTestCJKJP-Regular.ttf")},
        {QStringLiteral("Malgun Gothic"), QStringLiteral("RawPageTestCJKKR-Regular.ttf")},
    };
}

struct StandInSource {
    Lending lending;
    std::map<QString, std::string> planted;   // family -> these bytes instead of a file (a planted fsType)
    std::shared_ptr<int> calls = std::make_shared<int>(0);

    core::EngineFontSource source() const
    {
        return [lent = lending, bytes = planted, count = calls](const core::FontFaceRequest& asked) -> core::Result<std::string> {
            ++*count;
            const core::Error none{core::ErrorCode::NotFound, QLatin1String("error.font.noFace"), asked.family};
            if (const auto it = bytes.find(asked.family); it != bytes.end()) return it->second;
            const auto it = lent.find(asked.family);
            if (it == lent.end()) return none;
            std::string read = testFontBytes(it->second);
            if (read.empty()) return none;
            return read;
        };
    }
};

// Stage 8c T6: these faces LENT to typed text (`core::setTypedTextFaces`) for as long as this lives -- what the
// composition root does with the backend's real source. One at a time; it uninstalls on the way out.
struct LentTypedFaces {
    StandInSource standIn{tableLending(), {}, std::make_shared<int>(0)};
    core::text::FaceLibrary faces{standIn.source()};
    LentTypedFaces() { core::setTypedTextFaces(&faces); }
    ~LentTypedFaces() { core::setTypedTextFaces(nullptr); }
    LentTypedFaces(const LentTypedFaces&) = delete;
    LentTypedFaces& operator=(const LentTypedFaces&) = delete;
};

} // namespace rawpage::tests

#endif // RAWPAGE_TESTS_SUPPORT_TESTFACES_H
