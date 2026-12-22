// tst_conformancedialog -- Stage 8 T10 (`Stage8-SaveExport-Plan.md` D8-18): the conformance report's dialog, with a fake
// runner. Guide case A-64's widget half (`Stage8-SaveExport-Testing-Guide.md` §5.12); its product half, the window's own
// runner and view, is `tests/composition/tst_conformanceproduct.cpp`.
//
// WHAT IT DOES NOT COVER (convention 19): the check itself (`tst_conformance`); that a page shown is the page asked
// (the product case); the look of the table at 150 % -- a person's (none is in the guide: the table is text).

#include <catch2/catch_test_macros.hpp>

#include "ui/dialogs/ConformanceReportDialog.h"
#include "ui/dialogs/DialogSizer.h"
#include "ui/shell/Catalog.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QClipboard>
#include <QComboBox>
#include <QLabel>
#include <QLayout>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QTranslator>

#include <memory>
#include <optional>
#include <vector>

using namespace rawpage;
using core::ConformanceTarget;
using ui::ConformanceReportDialog;

namespace {

struct FakeRunner {
    int checks = 0;
    bool refuse = false;
    ConformanceReportDialog::CheckDone pending;
    std::vector<std::pair<int, std::optional<core::PdfRect>>> shown;
    std::vector<ConformanceTarget> chosen;

    ConformanceReportDialog::Runner runner()
    {
        ConformanceReportDialog::Runner r;
        r.check = [this](ConformanceReportDialog::CheckDone done) -> core::Status {
            ++checks;
            if (refuse) return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.rewrite.busy"), QString()};
            pending = std::move(done);
            return core::Status{};
        };
        r.show = [this](int page, std::optional<core::PdfRect> box) { shown.emplace_back(page, box); };
        r.chose = [this](ConformanceTarget target) { chosen.push_back(target); };
        return r;
    }
};

// Five reports: PDF/A-2b with three violations (an annotation's, a page's, the file's) and one rule past its cap;
// PDF/X-4 clean; the others one identification violation each.
core::ConformanceReports reports()
{
    core::ConformanceReports out;
    for (const ConformanceTarget target : core::kConformanceTargets) {
        core::ConformanceReport report;
        report.target = target;
        report.notChecked = {{QStringLiteral("syntax"), QStringLiteral("conformance.unchecked.syntax"), QStringLiteral("ISO 19005-2 6.1.4 ... 6.1.10")}};
        if (target == ConformanceTarget::PdfA2b) {
            report.violations = {
                {QStringLiteral("annotationFlags"), QStringLiteral("conformance.rule.annotationFlags"), QStringLiteral("ISO 19005-2 6.3.2"), 12, 2,
                 core::PdfRect{{400, 560}, {80, 40}}, QStringLiteral("6")},
                {QStringLiteral("unknownOperator"), QStringLiteral("conformance.rule.unknownOperator"), QStringLiteral("ISO 19005-2 6.2.2"), 5, 0,
                 std::nullopt, QStringLiteral("rawpageop")},
                {QStringLiteral("trailerId"), QStringLiteral("conformance.rule.trailerId"), QStringLiteral("ISO 19005-2 6.1.3"), -1, -1,
                 std::nullopt, QString()}};
            report.omitted[QStringLiteral("deviceColourNoIntent")] = 7;
        } else if (target != ConformanceTarget::PdfX4) {
            report.violations = {{QStringLiteral("identification"), QStringLiteral("conformance.rule.identification"), QStringLiteral("x"), 9, -1,
                                  std::nullopt, QStringLiteral("2B")}};
        } else {
            report.claimed = true;
        }
        out.reports.push_back(report);
    }
    return out;
}

void layOut(QWidget& widget)
{
    widget.show();
    for (QWidget* child : widget.findChildren<QWidget*>())
        if (QLayout* layout = child->layout()) layout->activate();
    if (widget.layout() != nullptr) widget.layout()->activate();
    QCoreApplication::processEvents();
}

} // namespace

TEST_CASE("conformancedialog opens on its target, asks for the check at once, and shows each violation with its rule, clause, page and object",
          "[conformancedialog][A-64]")
{
    FakeRunner fake;
    ConformanceReportDialog dialog(ConformanceTarget::PdfA2b, fake.runner());
    layOut(dialog);
    CHECK(fake.checks == 1);
    CHECK(dialog.isChecking());
    CHECK(dialog.state()->text() == ui::catalog::translate(ui::catalog::key::ConformanceChecking));
    CHECK_FALSE(dialog.againButton()->isEnabled());
    // The five targets, in their order, the one asked for chosen.
    REQUIRE(dialog.targets()->count() == 5);
    CHECK(dialog.targets()->currentIndex() == static_cast<int>(ConformanceTarget::PdfA2b));
    CHECK(dialog.targets()->itemText(0) == ui::catalog::translate(QStringLiteral("conformance.target.a1b")));

    auto done = std::move(fake.pending);
    done(reports());
    CHECK_FALSE(dialog.isChecking());
    CHECK(dialog.againButton()->isEnabled());
    // Rule 4: a widget case asserts a non-zero visible count before anything about the rows.
    REQUIRE(dialog.table()->isVisible());
    REQUIRE(dialog.table()->rowCount() == 4);   // three violations and the omitted rule's row
    CHECK(dialog.table()->item(0, 0)->text() == ui::catalog::translate(QStringLiteral("conformance.rule.annotationFlags")));
    CHECK(dialog.table()->item(0, 1)->text() == QStringLiteral("6"));
    CHECK(dialog.table()->item(0, 2)->text() == QStringLiteral("ISO 19005-2 6.3.2"));
    CHECK(dialog.table()->item(0, 3)->text() == QStringLiteral("3"));    // pages count from 1 on screen
    CHECK(dialog.table()->item(0, 4)->text() == QStringLiteral("12"));
    CHECK(dialog.table()->item(2, 3)->text() == ui::catalog::translate(ui::catalog::key::ConformanceDocument));
    CHECK(dialog.table()->item(2, 4)->text() == ui::catalog::translate(ui::catalog::key::ConformanceFile));
    CHECK(dialog.table()->item(3, 1)->text() == ui::catalog::translate(ui::catalog::key::ConformanceOmitted).arg(7));
    // The verdict counts the omitted too, and never says "conforms"; what is not checked is listed.
    CHECK(dialog.state()->text().contains(ui::catalog::translate(ui::catalog::key::ConformanceViolations).arg(10).arg(QStringLiteral("PDF/A-2b"))));
    CHECK(dialog.state()->text().contains(ui::catalog::translate(ui::catalog::key::ConformanceNotClaimed).arg(QStringLiteral("PDF/A-2b"))));
    REQUIRE(dialog.notChecked()->count() == 1);
    CHECK(dialog.notChecked()->item(0)->text().startsWith(ui::catalog::translate(QStringLiteral("conformance.unchecked.syntax"))));
    CHECK(dialog.bound()->isHidden());   // the PDF/X sentence is PDF/X's alone
}

TEST_CASE("conformancedialog a row chosen asks for its page and box, and a row of the document or an omitted rule asks for nothing",
          "[conformancedialog][A-64]")
{
    FakeRunner fake;
    ConformanceReportDialog dialog(ConformanceTarget::PdfA2b, fake.runner());
    layOut(dialog);
    auto done = std::move(fake.pending);
    done(reports());
    REQUIRE(dialog.table()->rowCount() == 4);
    dialog.chooseRow(0);
    REQUIRE(fake.shown.size() == 1);
    CHECK(fake.shown[0].first == 2);
    REQUIRE(fake.shown[0].second.has_value());
    CHECK(*fake.shown[0].second == core::PdfRect{{400, 560}, {80, 40}});
    dialog.chooseRow(1);
    REQUIRE(fake.shown.size() == 2);
    CHECK(fake.shown[1].first == 0);
    CHECK_FALSE(fake.shown[1].second.has_value());
    dialog.chooseRow(2);   // the file's own: no page
    dialog.chooseRow(3);   // "... and 7 more"
    CHECK(fake.shown.size() == 2);
}

TEST_CASE("conformancedialog another target shows its report at once, is said to the window, and PDF/X says who judged it",
          "[conformancedialog][A-64]")
{
    FakeRunner fake;
    ConformanceReportDialog dialog(ConformanceTarget::PdfA2b, fake.runner());
    layOut(dialog);
    auto done = std::move(fake.pending);
    done(reports());
    dialog.setTarget(ConformanceTarget::PdfX4);
    CHECK(fake.checks == 1);   // one check serves all five
    REQUIRE(fake.chosen == std::vector<ConformanceTarget>{ConformanceTarget::PdfX4});
    CHECK(dialog.target() == ConformanceTarget::PdfX4);
    CHECK(dialog.table()->rowCount() == 0);
    CHECK(dialog.state()->text().contains(ui::catalog::translate(ui::catalog::key::ConformanceClean).arg(QStringLiteral("PDF/X-4"))));
    CHECK(dialog.state()->text().contains(ui::catalog::translate(ui::catalog::key::ConformanceClaimed).arg(QStringLiteral("PDF/X-4"))));
    CHECK(dialog.bound()->isVisible());
    dialog.setTarget(ConformanceTarget::PdfA1b);
    CHECK(dialog.table()->rowCount() == 1);
    CHECK(dialog.bound()->isHidden());
}

TEST_CASE("conformancedialog Copy Report puts every row and every requirement not checked on the clipboard as text",
          "[conformancedialog][A-64]")
{
    FakeRunner fake;
    ConformanceReportDialog dialog(ConformanceTarget::PdfA2b, fake.runner());
    layOut(dialog);
    CHECK_FALSE(dialog.copyButton()->isEnabled());   // nothing to copy before the answer
    auto done = std::move(fake.pending);
    done(reports());
    REQUIRE(dialog.copyButton()->isEnabled());
    const QString text = dialog.reportText();
    for (const QString& part : {QStringLiteral("ISO 19005-2 6.3.2"), QStringLiteral("ISO 19005-2 6.2.2"), QStringLiteral("ISO 19005-2 6.1.3"),
                                QStringLiteral("rawpageop"), QStringLiteral("ISO 19005-2 6.1.4 ... 6.1.10"),
                                ui::catalog::translate(QStringLiteral("conformance.rule.deviceColourNoIntent")),
                                ui::catalog::translate(ui::catalog::key::ConformanceNotChecked)})
        CHECK(text.contains(part));
    dialog.copyButton()->click();
    REQUIRE(QApplication::clipboard() != nullptr);
    CHECK(QApplication::clipboard()->text() == text);
}

TEST_CASE("conformancedialog a refused check is said in place, Check Again asks again, and an answer after closing reaches nothing",
          "[conformancedialog][A-64]")
{
    FakeRunner fake;
    fake.refuse = true;
    ConformanceReportDialog::CheckDone late;
    {
        ConformanceReportDialog dialog(ConformanceTarget::PdfA1b, fake.runner());
        layOut(dialog);
        CHECK(fake.checks == 1);
        CHECK_FALSE(dialog.isChecking());
        CHECK(dialog.state()->text().contains(ui::catalog::translateError(QStringLiteral("error.rewrite.busy"), QString())));
        fake.refuse = false;
        dialog.againButton()->click();
        CHECK(fake.checks == 2);
        CHECK(dialog.isChecking());
        // The answer's refusal is said too: an encrypted document.
        auto done = std::move(fake.pending);
        done(core::Error{core::ErrorCode::Unsupported, QLatin1String("error.pdf.encrypted"), QString()});
        CHECK(dialog.state()->text().contains(ui::catalog::translateError(QStringLiteral("error.pdf.encrypted"), QString())));
        CHECK(dialog.table()->rowCount() == 0);
        dialog.againButton()->click();
        late = std::move(fake.pending);
    }
    late(reports());   // the dialog is gone: nothing to reach, nothing to crash
    SUCCEED();
}

// Stage 8 guide I-42, found at M-04: four rules' words ended in `%1`, the copy's list filled it and the report's table did
// not, so the table and *Copy Report* showed `%1`. The cases above never showed one of the four. EVERY rule of the table
// here, read from `ConformanceRules.def` (convention 17), in both shipped locales.
TEST_CASE("conformancedialog no rule shows a placeholder and what is left names its context", "[conformancedialog][I-42][A-141]")
{
    const std::vector<QString> keys{
#define RAWPAGE_CONFORMANCE_RULE(Enumerator, Id, Targets, ClauseA1, ClauseA23, Key) QStringLiteral(Key),
#define RAWPAGE_CONFORMANCE_UNCHECKED(Enumerator, Id, Targets, ClauseA1, ClauseA23, Key)
#include "pdf/ops/ConformanceRules.def"
    };
    REQUIRE(keys.size() >= 50);
    core::ConformanceReports every;
    for (const ConformanceTarget target : core::kConformanceTargets) {
        core::ConformanceReport report;
        report.target = target;
        for (const QString& key : keys) {
            const QString rule = key.section(QLatin1Char('.'), -1);
            report.violations.push_back({rule, key, QStringLiteral("6.1"), 7, 1, std::nullopt, QStringLiteral("the-context")});
            report.omitted[rule] = 3;
        }
        every.reports.push_back(report);
    }

    for (const char* locale : {"en", "zh_TW"}) {
        CAPTURE(locale);
        QTranslator catalog;
        REQUIRE(catalog.load(QDir(QCoreApplication::applicationDirPath())
                                 .filePath(QStringLiteral("i18n/rawpage_%1.qm").arg(QLatin1String(locale)))));
        REQUIRE(QCoreApplication::installTranslator(&catalog));
        {
            FakeRunner fake;
            ConformanceReportDialog dialog(ConformanceTarget::PdfA2b, fake.runner());
            layOut(dialog);
            auto done = std::move(fake.pending);
            done(every);
            REQUIRE(dialog.table()->rowCount() == static_cast<int>(2 * keys.size()));
            QStringList withPlaceholder;
            for (int row = 0; row < dialog.table()->rowCount(); ++row) {
                const QString words = dialog.table()->item(row, 0)->text();
                if (words.contains(QLatin1Char('%')) || words.startsWith(QStringLiteral("conformance."))) withPlaceholder << words;
            }
            INFO(withPlaceholder.join(QLatin1Char('\n')).toStdString());
            CHECK(withPlaceholder.isEmpty());
            CHECK_FALSE(dialog.reportText().contains(QStringLiteral("%1")));
            // What a copy lists as left: the words, the context, the page -- each only where there is one.
            const QString words = ui::catalog::translate(QStringLiteral("conformance.rule.xmpSchema"));
            const QString page = ui::catalog::translate(ui::catalog::key::ConformanceColumnPage);
            core::ConformanceViolation v = every.reports.front().violations.front();
            v.key = QStringLiteral("conformance.rule.xmpSchema");
            CHECK(ConformanceReportDialog::lineFor(v) == words + QStringLiteral(": the-context -- ") + page + QStringLiteral(" 2"));
            v.page = -1;
            CHECK(ConformanceReportDialog::lineFor(v) == words + QStringLiteral(": the-context"));
            v.context.clear();
            CHECK(ConformanceReportDialog::lineFor(v) == words);
        }
        QCoreApplication::removeTranslator(&catalog);
    }
}

// Stage 8 guide I-48, the user's at M-04: the report opened at its content's 662 by 568 on a screen of 2,560 by 1,440 --
// a strip on a 4K monitor. It asks for 1250 by 650 of Qt's units now, its content's size where that is more, and the
// dialog sizer still caps it to its screen (offscreen's 800 by 800 here, so the cap is seen too).
TEST_CASE("conformancedialog asks to open at 1250 by 650 and is capped by its screen", "[conformancedialog][S8-I-48][A-148]")
{
    FakeRunner fake;
    ConformanceReportDialog dialog(ConformanceTarget::PdfA2b, fake.runner());
    CHECK(ConformanceReportDialog::openingSize() == QSize(1250, 650));
    CHECK(dialog.sizeHint() == ConformanceReportDialog::openingSize());
    const QSize content = ui::DialogSizer::contentSize(dialog);
    CHECK(content.width() >= 1250);
    CHECK(content.height() >= 650);
    // The control: what the dialog's own layout asks is less -- the size it opened at before.
    CHECK(dialog.QDialog::sizeHint().width() < 1250);
    ui::DialogSizer sizer;
    sizer.install(*qApp);
    dialog.show();
    QApplication::processEvents();
    const QSize available = ui::DialogSizer::availableFor(dialog);
    CHECK(dialog.size() == content.boundedTo(available));
    dialog.hide();
}
