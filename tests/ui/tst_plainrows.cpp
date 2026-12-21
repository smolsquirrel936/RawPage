// tst_plainrows -- Stage 8 guide I-43 (`Stage8-SaveExport-Testing-Guide.md` section 8), case A-142: a table's chosen row is a
// plain wash, without the windows11 style's accent bar over each cell's first letter. The bar is the style's DEFAULT, and
// it was removed one view at a time (S6 guide I-46, S7 guide I-37) until a new table brought it back: so the second case
// here reads `ui/`'s sources and refuses a table that does not call `showPlainRows` (convention 27).
//
// WHAT IT DOES NOT COVER (convention 19): the windows11 style itself offscreen, where an Unknown colour scheme draws no bar
// -- a stand-in paints it, where that style does; the last case asks the real one, on `QT_QPA_PLATFORM=windows` only. The
// Shortcuts page is reached by the source reading alone. Lists and trees are not read: measured on that
// platform 2026-12-22, a list's bar and an indented tree's stand beside the text, and a flat tree has none.

#include <catch2/catch_test_macros.hpp>

#include "ui/dialogs/ConformanceReportDialog.h"
#include "ui/dialogs/DocumentPropertiesDialog.h"
#include "ui/dialogs/MergeDialog.h"
#include "ui/dialogs/PlainRows.h"

#include <QCoreApplication>
#include <QDirIterator>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QProxyStyle>
#include <QRegularExpression>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTabWidget>

#include <functional>
#include <memory>

using namespace rawpage;

namespace {

// What the windows11 style draws for a selected ROW panel: no fill, and a bar at the rect's left (`tst_stamps`' stand-in).
class AccentRowStyle final : public QProxyStyle {
public:
    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override
    {
        const auto* row = qstyleoption_cast<const QStyleOptionViewItem*>(option);
        if (element != PE_PanelItemViewRow || row == nullptr || !option->state.testFlag(State_Selected)) {
            QProxyStyle::drawPrimitive(element, option, painter, widget);
            return;
        }
        QStyleOptionViewItem plain(*row);
        plain.state.setFlag(State_Selected, false);
        QProxyStyle::drawPrimitive(element, &plain, painter, widget);
        const QRect& rect = option->rect;
        painter->fillRect(QRect(rect.left() + 3, rect.top() + rect.height() / 4, 2, rect.height() / 2), QColor(0x00, 0x78, 0xD4));
    }
};

core::ConformanceReports twoViolations()
{
    core::ConformanceReports out;
    for (const core::ConformanceTarget target : core::kConformanceTargets) {
        core::ConformanceReport report;
        report.target = target;
        for (int i = 0; i < 2; ++i)
            report.violations.push_back({QStringLiteral("trailerId"), QStringLiteral("conformance.rule.trailerId"), QStringLiteral("6.1.3"), -1, -1,
                                         std::nullopt, QString()});
        out.reports.push_back(report);
    }
    return out;
}

struct Subject {
    const char* name;
    std::function<std::unique_ptr<QDialog>()> make;
    const char* table;
};

const std::vector<Subject>& subjects()
{
    static const std::vector<Subject> all{
        {"conformance report",
         [] {
             ui::ConformanceReportDialog::Runner runner;
             runner.check = [](ui::ConformanceReportDialog::CheckDone) { return core::Status{}; };
             auto dialog = std::make_unique<ui::ConformanceReportDialog>(core::ConformanceTarget::PdfA2b, runner);
             dialog->showReports(twoViolations());
             return dialog;
         },
         "conformanceViolations"},
        {"merge",
         [] {
             auto dialog = std::make_unique<ui::MergeDialog>(core::MergeOptions{}, [](const QString&) -> core::Result<int> { return 3; });
             dialog->addFiles({QStringLiteral("a.pdf"), QStringLiteral("b.pdf")});
             return dialog;
         },
         "mergeInputs"},
        {"document properties",
         [] {
             ui::DocumentPropertiesDialog::Properties properties;
             properties.editable = true;
             properties.pageCount = 1;
             properties.info.custom = {{QStringLiteral("Department"), QStringLiteral("Records")}, {QStringLiteral("Office"), QStringLiteral("North")}};
             return std::make_unique<ui::DocumentPropertiesDialog>(properties);
         },
         "documentPropertiesCustom"}};
    return all;
}

// The subject's table, laid out with its tab in front and its first row chosen. Never on a screen: the dialog is shown to
// Qt alone (`WA_DontShowOnScreen`), so the desktop case disturbs nobody.
QTableWidget* chosen(QDialog& dialog, const char* name)
{
    auto* table = dialog.findChild<QTableWidget*>(QLatin1String(name));
    REQUIRE(table != nullptr);
    if (auto* tabs = dialog.findChild<QTabWidget*>()) {
        for (int i = 0; i < tabs->count(); ++i)
            if (tabs->widget(i)->isAncestorOf(table)) tabs->setCurrentIndex(i);
    }
    dialog.setAttribute(Qt::WA_DontShowOnScreen);
    dialog.show();
    QCoreApplication::processEvents();
    REQUIRE(table->isVisible());
    REQUIRE(table->rowCount() >= 2);
    return table;
}

void choose(QTableWidget& table)
{
    table.selectionModel()->select(table.model()->index(0, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    REQUIRE(table.item(0, 0)->isSelected());
}

// WHAT CHOOSING THE ROW ADDS, read against the same row unchosen: `bar`, the strongly blue pixels that were not dark or blue
// before; `washed`, the ground near the first cell's right edge changed. Against itself and not by hue alone, because on
// the `windows` platform the text is smoothed in colour and its fringes are blue too (measured 2026-12-22: 1,087 such
// pixels in the report's table with no bar in it).
struct Added {
    int bar = 0;
    bool washed = false;
};
Added added(QTableWidget& table)
{
    table.clearSelection();
    const QImage before = table.viewport()->grab().toImage();
    choose(table);
    const QImage after = table.viewport()->grab().toImage();
    REQUIRE(after.size() == before.size());
    Added out;
    for (int y = 0; y < after.height(); ++y) {
        for (int x = 0; x < after.width(); ++x) {
            const QColor now = after.pixelColor(x, y);
            if (now.blue() - now.red() > 80 && now.blue() > now.green() && before.pixelColor(x, y).red() - now.red() > 80) ++out.bar;
        }
    }
    const QRect cell = table.visualRect(table.model()->index(0, 0));
    const double scale = after.devicePixelRatio();
    const QPoint at(static_cast<int>((cell.right() - 6) * scale), static_cast<int>((cell.top() + 3) * scale));
    out.washed = after.pixelColor(at) != before.pixelColor(at);
    return out;
}

} // namespace

TEST_CASE("plainrows a table's chosen row is a wash without the accent bar", "[plainrows][I-43][A-142]")
{
    for (const Subject& subject : subjects()) {
        CAPTURE(subject.name);
        const std::unique_ptr<QDialog> dialog = subject.make();
        QTableWidget* table = chosen(*dialog, subject.table);
        auto* ours = qobject_cast<QProxyStyle*>(table->style());
        REQUIRE(ours != nullptr);
        // The CONTROL first (convention 7): under the stand-in alone the table shows the bar.
        auto* accent = new AccentRowStyle;
        table->setStyle(accent);
        CHECK(added(*table).bar > 0);
        ours->setBaseStyle(accent);   // the proxy owns its base from here
        table->setStyle(ours);
        const Added plain = added(*table);
        CHECK(plain.bar == 0);
        CHECK(plain.washed);
    }
}

// Every table `ui/` makes, read as text (convention 8). A file that makes one calls `showPlainRows` once for each whose
// rows can be chosen, or turns that table's selection off.
TEST_CASE("plainrows no table in the sources is left with the style's accent bar", "[plainrows][I-43][A-142]")
{
    static const QRegularExpression made(QStringLiteral("(\\w+)\\s*=\\s*new\\s+(?:QTableWidget|QTableView)\\b"));
    static const QRegularExpression any(QStringLiteral("new\\s+(?:QTableWidget|QTableView)\\b"));
    int tables = 0;
    QStringList left;
    QDirIterator files(QStringLiteral(RAWPAGE_CORPUS_DIR "/../ui"), {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files,
                       QDirIterator::Subdirectories);
    while (files.hasNext()) {
        QFile file(files.next());
        REQUIRE(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        int named = 0;
        for (auto it = made.globalMatch(text); it.hasNext();) {
            const QString name = it.next().captured(1);
            ++named;
            if (!text.contains(QStringLiteral("showPlainRows(*%1)").arg(name))
                && !text.contains(QStringLiteral("%1->setSelectionMode(QAbstractItemView::NoSelection)").arg(name)))
                left << file.fileName() + QStringLiteral(": ") + name;
        }
        int all = 0;
        for (auto it = any.globalMatch(text); it.hasNext(); it.next()) ++all;
        if (all != named) left << file.fileName() + QStringLiteral(": a table made without a name this case can read");
        tables += all;
    }
    INFO(left.join(QLatin1Char('\n')).toStdString());
    CHECK(left.isEmpty());
    CHECK(tables >= 6);   // six on 2026-12-22: a reading that finds none finds nothing wrong
}

// The REAL windows11 style, in the system's scheme and accent: `QT_QPA_PLATFORM=windows` only. Nothing appears on the
// screen (`chosen`).
TEST_CASE("plainrows no table shows the accent bar on the windows11 style", "[plainrows][I-43][I-43-desktop]")
{
    if (QGuiApplication::platformName() != QStringLiteral("windows")) {
        SUCCEED("runs on QT_QPA_PLATFORM=windows only");
        return;
    }
    for (const Subject& subject : subjects()) {
        CAPTURE(subject.name);
        const std::unique_ptr<QDialog> dialog = subject.make();
        QTableWidget* table = chosen(*dialog, subject.table);
        QStyle* ours = table->style();
        table->setStyle(nullptr);   // the CONTROL: the application's own style shows the bar here
        INFO("style " << table->style()->name().toStdString());
        CHECK(added(*table).bar > 0);
        table->setStyle(ours);
        const Added plain = added(*table);
        CHECK(plain.bar == 0);
        CHECK(plain.washed);
    }
}
