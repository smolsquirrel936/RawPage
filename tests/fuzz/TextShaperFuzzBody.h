// The body of `fuzz_text_shaper` -- Stage 8c T3, decision D8c-4 (`Stage8c-Scripts-Plan.md` §3.3) -- in a header for
// `LexerFuzzBody.h`'s reason: the target builds only under `portable-fuzz` (clang and libFuzzer, Linux), so
// `tests/unit/tst_textshaper.cpp` replays the SAME function on every Windows `ctest` run. That is not fuzzing; it keeps
// the entry point compiling and makes a Linux finding reproducible in `x64-debug`.
//
// WHY THIS TARGET EXISTS. Every string `core/text/TextShaper` is given is somebody's: a comment's text, its author, a
// page label, a header's template, a document's title -- each from an untrusted PDF or a user's typing. The shaper
// walks it with ICU's bidi and break iterators and HarfBuzz, and keeps UTF-16 indices across all three; a lone
// surrogate, a run of bidi controls, a mark with no base, a joiner between two scripts, or ten thousand alternating
// directions is where an index goes out of range or a loop does not end.
//
// THE DECODING.
//   byte 0      options: & 0x03 Han's language; & 0x04 Helvetica offered (its widths, Windows-1252 only, as the
//               typed text gives them); & 0x78 >> 3 the width, 0 meaning none, else that many halves of an em
//   the rest    the text: UTF-8 when byte 0's 0x80 is clear (so a seed is a text file), else raw UTF-16LE units --
//               lone surrogates included, which UTF-8 cannot carry -- split at line feeds into paragraphs, as the
//               shaper's callers do. At most `kFuzzMaxShaperUnits` units are shaped.
//
// THE FACES are `tests/fonts/`' OFL faces lent under the table's families (`tests/support/TestFaces.h`), read once.
//
// THE INVARIANTS, each a defect the shaper could plausibly have:
//   * RUNS    -- the runs tile the paragraph in logical order, none empty; an embedded run has a face and no other
//                does; every glyph of an embedded run is the face's (its id below the face's glyph count) and its
//                cluster inside the run, clusters monotone in the run's direction;
//   * LINES   -- the lines tile the paragraph in order, each `start <= inkEnd <= end`, and a line's runs tile
//                `[start, inkEnd)` exactly; with no width there is one line;
//   * FINITE  -- every advance, offset and width is finite;
//   * ORDER   -- `displayOrder` of the paragraph's levels is a permutation of its kept indices.
//
// WHAT IS NOT A FINDING: an uncovered run (a character no face draws -- the caller's to refuse or to name).

#ifndef RAWPAGE_TESTS_FUZZ_TEXTSHAPERFUZZBODY_H
#define RAWPAGE_TESTS_FUZZ_TEXTSHAPERFUZZBODY_H

#include "core/doc/TypedText.h"
#include "core/text/FaceLibrary.h"
#include "core/text/TextShaper.h"
#include "tests/support/TestFaces.h"

#include <QString>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rawpage::fuzz {

inline constexpr int kFuzzMaxShaperUnits = 4096;

struct TextShaperVerdict {
    bool ok = true;
    std::string failure;
    int paragraphs = 0;
    int lines = 0;
    int runs = 0;
};

namespace shaperdetail {

struct Fixture {
    tests::StandInSource standIn{tests::tableLending(), {}, std::make_shared<int>(0)};
    core::text::FaceLibrary faces{standIn.source()};
    core::text::TextShaper shaper{faces};
};

inline Fixture& fixture()
{
    static Fixture f;
    return f;
}

inline bool finite(double v) { return std::isfinite(v); }

inline std::string checkParagraph(const core::text::ShapedParagraph& p, bool widthGiven)
{
    using core::text::RunKind;
    const int n = static_cast<int>(p.text.size());
    // RUNS
    int at = 0;
    for (const core::text::ShapedRun& r : p.runs) {
        if (r.start != at || r.end <= r.start) return "runs do not tile the paragraph at " + std::to_string(at);
        at = r.end;
        if ((r.kind == RunKind::Embedded) != static_cast<bool>(r.face)) return "a run's face and kind disagree";
    }
    if (at != n) return "runs end at " + std::to_string(at) + " of " + std::to_string(n);
    // LINES
    if (p.lines.empty()) return "no line";
    if (!widthGiven && p.lines.size() != 1) return "lines with no width";
    int lineAt = 0;
    for (const core::text::ShapedLine& line : p.lines) {
        if (line.start != lineAt || line.start > line.inkEnd || line.inkEnd > line.end)
            return "lines do not tile the paragraph at " + std::to_string(lineAt);
        lineAt = line.end;
        if (!finite(line.width)) return "a line's width is not finite";
        std::vector<std::pair<int, int>> spans;
        for (const core::text::ShapedRun& r : line.runs) {
            spans.emplace_back(r.start, r.end);
            if (!finite(r.width)) return "a run's width is not finite";
            int previous = -1;
            for (std::size_t g = 0; g < r.glyphs.size(); ++g) {
                const core::text::ShapedGlyph& glyph = r.glyphs[g];
                if (!finite(glyph.advance) || !finite(glyph.xOffset) || !finite(glyph.yOffset))
                    return "a glyph's position is not finite";
                if (glyph.cluster < r.start || glyph.cluster >= r.end) return "a glyph's cluster is outside its run";
                if (r.kind == RunKind::Embedded) {
                    if (glyph.glyph >= static_cast<unsigned>(r.face->glyphCount())) return "a glyph id past the face's glyphs";
                    if (previous >= 0 && (r.rightToLeft() ? glyph.cluster > previous : glyph.cluster < previous))
                        return "clusters not monotone in the run's direction";
                    previous = glyph.cluster;
                }
            }
        }
        std::sort(spans.begin(), spans.end());
        int spanAt = line.start;
        for (const auto& [from, to] : spans) {
            if (from != spanAt || to <= from) return "a line's runs do not tile its ink";
            spanAt = to;
        }
        if (spanAt != line.inkEnd) return "a line's runs end before its ink";
    }
    if (lineAt != n) return "lines end before the paragraph";
    // ORDER
    const core::text::BidiLevels bidi = core::text::bidiLevels(p.text, std::nullopt);
    if (bidi.levels.size() == static_cast<std::size_t>(n)) {
        std::vector<int> order = core::text::displayOrder(bidi.levels);
        std::vector<int> kept;
        for (int i = 0; i < n; ++i)
            if (bidi.levels[static_cast<std::size_t>(i)] != core::text::kBidiRemoved) kept.push_back(i);
        std::sort(order.begin(), order.end());
        if (order != kept) return "the display order is not a permutation";
    } else if (n > 0) {
        return "ICU gave no levels";
    }
    return {};
}

} // namespace shaperdetail

inline TextShaperVerdict textShaperFuzzOnce(const std::uint8_t* data, std::size_t size)
{
    TextShaperVerdict verdict;
    if (size == 0) return verdict;
    const std::uint8_t options = data[0];
    QString text;
    if (options & 0x80) {
        for (std::size_t i = 1; i + 1 < size; i += 2)
            text += QChar(static_cast<char16_t>(data[i] | (data[i + 1] << 8)));
    } else {
        text = QString::fromUtf8(reinterpret_cast<const char*>(data + 1), static_cast<qsizetype>(size - 1));
    }
    if (text.size() > kFuzzMaxShaperUnits) text.truncate(kFuzzMaxShaperUnits);

    core::text::ShapeOptions shape;
    shape.han = static_cast<core::text::HanLanguage>(options & 0x03);
    if (options & 0x04) {
        shape.helvetica = [](char32_t c) -> std::optional<int> {
            const auto code = core::winAnsiCode(c);
            if (!code) return std::nullopt;
            return core::helveticaWidth(*code);
        };
    }
    const int halves = (options & 0x78) >> 3;
    const std::optional<double> width = halves == 0 ? std::nullopt : std::optional<double>(halves * 0.5);

    shaperdetail::Fixture& f = shaperdetail::fixture();
    for (const QString& paragraph : text.split(QLatin1Char('\n'))) {
        const core::text::ShapedParagraph p = f.shaper.shape(paragraph, shape, width);
        ++verdict.paragraphs;
        verdict.lines += static_cast<int>(p.lines.size());
        verdict.runs += static_cast<int>(p.runs.size());
        const std::string failure = shaperdetail::checkParagraph(p, width.has_value());
        if (!failure.empty()) {
            verdict.ok = false;
            verdict.failure = failure;
            return verdict;
        }
    }
    return verdict;
}

} // namespace rawpage::fuzz

#endif // RAWPAGE_TESTS_FUZZ_TEXTSHAPERFUZZBODY_H
