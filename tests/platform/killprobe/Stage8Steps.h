// tests/platform/killprobe/Stage8Steps -- Stage 8's two commands in the kill rotation: `rawpage_killprobe stage8` runs one
// per step, and `tst_recoverykill` runs them again to know what any number of them left. Stage 8 guide case A-110
// (`Stage8-SaveExport-Testing-Guide.md` §5.22), built 2026-12-14 on the user's answer to T13's first question.
//
// DETERMINISTIC BY CONSTRUCTION, as `AnnotationSteps.h` is: every title, name, date and colour is a function of the step's
// number alone, so step k built in the probe and step k built in the harness are the same command.
//
// THE CYCLE, three steps, both of Stage 8's commands (D8-1) and the comment the second bakes. Steps count from 1; with
// c = (k - 1) % 3 and the page p = ((k - 1) / 3) % pages:
//   c == 0   EditMetadata      the Title and the Subject, `kill-<k>` and a line naming the step -- both halves, Info and XMP
//   c == 1   AddAnnotation     a HIGHLIGHT on page p, `/NM` kill8-hl-<k>, with no appearance of the file's own
//   c == 2   FlattenContent    the comments of page p, as on screen -- the highlight just added baked from the appearance
//                              RawPage draws for it (`tst_flatten`'s "an unsaved comment is baked") -- under a KEY made
//                              from k: a flatten's key names its decoration in the file and travels in its journal line,
//                              so a fresh command's random key would make the harness's file differ from the replay's
//                              by that name alone (found the day it was written: every run that replayed a flatten)
// Every flatten has something to bake, so the cycle runs forever without a refusal.

#ifndef RAWPAGE_TESTS_PLATFORM_KILLPROBE_STAGE8STEPS_H
#define RAWPAGE_TESTS_PLATFORM_KILLPROBE_STAGE8STEPS_H

#include "core/cmd/Command.h"
#include "core/cmd/commands/AnnotationCommands.h"
#include "core/cmd/commands/FlattenCommands.h"
#include "core/cmd/commands/MetadataCommands.h"
#include "core/doc/Annotation.h"
#include "core/doc/AnnotationGeometry.h"
#include "core/doc/Document.h"
#include "core/doc/Flatten.h"
#include "core/doc/Metadata.h"
#include "core/doc/PageTree.h"

#include <QCryptographicHash>
#include <QString>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace rawpage::tests::killsteps {

inline constexpr std::int64_t kStage8Now = 1797206400;   // 2026-12-14, every step's date
inline constexpr int kStage8Cycle = 3;

inline QString stage8HighlightName(int k) { return QStringLiteral("kill8-hl-%1").arg(k); }

// Step `k` (1-based) of the cycle, for `document` -- whose page count places it.
inline std::unique_ptr<core::Command> stage8Step(int k, const core::Document& document)
{
    const int pages = std::max(1, document.pages().count());
    const int lap = (k - 1) / kStage8Cycle;
    const int page = lap % pages;
    const double row = 720.0 - 24.0 * (lap % 25);
    switch ((k - 1) % kStage8Cycle) {
    case 0: {
        core::MetadataEdit edit;
        edit.fields = {{core::Metadata::Field::Title, QStringLiteral("kill-%1").arg(k)},
                       {core::Metadata::Field::Subject, QStringLiteral("step %1 of the Stage 8 kill cycle").arg(k)}};
        return std::make_unique<core::EditMetadataCommand>(std::move(edit));
    }
    case 1: {
        core::Annotation highlight = core::newAnnotation(core::AnnotationSubtype::Highlight, page, QStringLiteral("kill probe"), kStage8Now + k);
        highlight.nm = stage8HighlightName(k);
        highlight.id = core::AnnotationId::ofCreated(highlight.nm);
        highlight.quadPoints = {72, row + 10, 300, row + 10, 72, row - 4, 300, row - 4};
        highlight.rect = *core::boundsOfPoints(highlight.quadPoints);
        highlight.color = {1.0, 1.0, 0.0};
        return std::make_unique<core::AddAnnotationCommand>(std::vector<core::Annotation>{highlight});
    }
    default: {
        core::FlattenOptions options;
        options.pages = {page};
        options.reading = core::FlattenReading::Screen;
        options.comments = true;
        options.fields = false;
        const QString key = QString::fromLatin1(
            QCryptographicHash::hash(QStringLiteral("kill8-flatten-%1").arg(k).toUtf8(), QCryptographicHash::Md5).toHex());
        return std::make_unique<core::FlattenContentCommand>(std::move(options), key);
    }
    }
}

} // namespace rawpage::tests::killsteps

#endif // RAWPAGE_TESTS_PLATFORM_KILLPROBE_STAGE8STEPS_H
