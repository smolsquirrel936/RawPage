// tst_dialogsizer -- Stage 8 guide I-33 (`Stage8-SaveExport-Testing-Guide.md` §8, case A-137): a dialog of ours opens at
// the size that shows its whole content, capped to its screen; a scroll area or a table in it scrolls only where the
// screen is too small.
//
// TWO CLAIMS, judged apart, because this platform's screen is small (its size is printed): the CONTENT SIZE is right --
// the dialog resized to it needs no scroll bar anywhere -- and the OPENING SIZE is the rule's -- in each dimension the
// content's, or the screen's cap where the content is larger, never the smaller size Qt chose. THE CONTROL: with no
// sizer installed the same dialog opens at Qt's size and its options scroll -- the defect I-33 names, measured here.
// AND WHERE IT MUST NOT FIRE (convention 22): a dialog its own code sized, a dialog shown a second time, and Qt's own
// message box are left as they were.
//
// WHAT IT DOES NOT COVER (convention 19): that the PRODUCT installs the sizer -- `app::Application`'s constructor
// does, and no suite builds that application; a size on `QT_QPA_PLATFORM=windows` at 150 % (offscreen font metrics
// are about twice Windows', `CLAUDE.md` -> *Traps*), which the walk sees; and every one of the product's 37 dialogs
// opened here -- the rule is applied to every `QDialog` whose class is `rawpage::` (`DialogSizer::covers`), and the two
// whose bodies scroll, *Optimize PDF* and *Recovery*, are the ones measured.

#include <catch2/catch_test_macros.hpp>

#include "core/doc/OptimizeProfile.h"
#include "ui/dialogs/DialogSizer.h"
#include "ui/dialogs/OptimizerDialog.h"
#include "ui/dialogs/RecoveryDialog.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QLabel>
#include <QMessageBox>
#include <QScreen>
#include <QWindow>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

#include <iostream>
#include <memory>
#include <vector>

using namespace rawpage;

namespace rawpage::tests {

// A dialog of ours (its class is `rawpage::`) whose code sizes it itself.
class SelfSizedDialog : public QDialog {
    Q_OBJECT
public:
    SelfSizedDialog()
    {
        auto* layout = new QVBoxLayout(this);
        auto* scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        auto* tall = new QLabel(QStringLiteral("tall"));
        tall->setMinimumSize(300, 1500);
        scroll->setWidget(tall);
        layout->addWidget(scroll);
        resize(220, 160);
    }
};

} // namespace rawpage::tests

namespace {

ui::OptimizerDialog::Runner idleRunner()
{
    ui::OptimizerDialog::Runner runner;
    runner.audit = [](ui::OptimizerDialog::AuditDone) { return core::Status{}; };
    runner.estimate = [](core::RewriteOptions, ui::OptimizerDialog::Progress, ui::OptimizerDialog::EstimateDone) {
        return core::Status{};
    };
    runner.cancel = [] {};
    return runner;
}

std::vector<ui::RecoveryDialog::Offer> manyOffers()
{
    std::vector<ui::RecoveryDialog::Offer> offers;
    for (int i = 0; i < 9; ++i)
        offers.push_back({QStringLiteral("document-%1.pdf").arg(i), QStringLiteral("C:/docs/document-%1.pdf").arg(i),
                          ui::RecoveryDialog::Offer::State::IntoFile, {}});
    return offers;
}

// Whether anything in `dialog` would have to scroll at its present size: a scroll area or a list or table in it whose
// scroll bar has anywhere to go.
bool anythingScrolls(QDialog& dialog)
{
    if (QLayout* layout = dialog.layout()) layout->activate();
    QApplication::processEvents();
    for (QAbstractScrollArea* area : dialog.findChildren<QAbstractScrollArea*>()) {
        if (area->window() != &dialog || !area->isVisibleTo(&dialog)) continue;
        if (qobject_cast<QScrollArea*>(area) == nullptr && qobject_cast<QAbstractItemView*>(area) == nullptr) continue;
        if (area->verticalScrollBar()->maximum() > 0 || area->horizontalScrollBar()->maximum() > 0) {
            std::cout << "  scrolls: " << area->metaObject()->className() << " '" << area->objectName().toStdString() << "' "
                      << area->width() << "x" << area->height() << " v" << area->verticalScrollBar()->maximum() << " h"
                      << area->horizontalScrollBar()->maximum() << '\n';
            return true;
        }
    }
    return false;
}

// In each dimension: the content's size, or the cap where the content is larger -- and never below what Qt chose.
void holdsTheRule(QDialog& dialog, const QSize& content, const QSize& available, const QSize& qtChose)
{
    const QSize opened = dialog.size();
    INFO("content " << content.width() << "x" << content.height() << ", available " << available.width() << "x"
                    << available.height() << ", Qt chose " << qtChose.width() << "x" << qtChose.height() << ", opened "
                    << opened.width() << "x" << opened.height());
    CHECK(opened.width() == std::min(std::max(content.width(), qtChose.width()), available.width()));
    CHECK(opened.height() == std::min(std::max(content.height(), qtChose.height()), available.height()));
}

template <typename Make>
void measure(const char* name, Make make)
{
    INFO(name);
    // Qt's size: the same dialog, shown with no sizer.
    QSize qtChose;
    bool qtScrolled = false;
    {
        auto plain = make();
        plain->show();
        QApplication::processEvents();
        qtChose = plain->size();
        qtScrolled = anythingScrolls(*plain);
    }
    // THE CONTROL: at Qt's size it scrolls -- the defect.
    CHECK(qtScrolled);

    ui::DialogSizer sizer;
    sizer.install(*qApp);
    auto dialog = make();
    const QSize content = ui::DialogSizer::contentSize(*dialog);
    dialog->show();
    QApplication::processEvents();
    // The cap, read HERE and not from the sizer (a sizer capping short would agree with itself): the screen's available
    // area less the window's frame, known from the show.
    REQUIRE(dialog->windowHandle() != nullptr);
    const QSize available = dialog->screen()->availableGeometry().marginsRemoved(dialog->windowHandle()->frameMargins()).size();
    CHECK(ui::DialogSizer::availableFor(*dialog) == available);
    std::cout << "dialog sizer " << name << ": content " << content.width() << "x" << content.height() << ", available "
              << available.width() << "x" << available.height() << ", Qt chose " << qtChose.width() << "x"
              << qtChose.height() << ", opened " << dialog->width() << "x" << dialog->height() << "\n";
    holdsTheRule(*dialog, content, available, qtChose);

    // The content size is right: resized to it, nothing scrolls.
    dialog->resize(content);
    CHECK_FALSE(anythingScrolls(*dialog));

    // Shown a second time, it keeps the size it was left at.
    const QSize left(content.width() - 10, content.height() - 10);
    dialog->resize(left);
    dialog->hide();
    dialog->show();
    QApplication::processEvents();
    CHECK(dialog->size() == left);
}

} // namespace

TEST_CASE("dialog sizer Optimize PDF opens showing its options and its table, capped to its screen",
          "[dialogsizer][A-137][S8-I-33]")
{
    measure("optimize", [] {
        return std::make_unique<ui::OptimizerDialog>(nullptr, QStringLiteral(":standard"), core::PdfVersionTarget::Document,
                                                     false, idleRunner());
    });
}

TEST_CASE("dialog sizer Recovery opens showing every document it offers, capped to its screen",
          "[dialogsizer][A-137][S8-I-33]")
{
    measure("recovery", [] { return std::make_unique<ui::RecoveryDialog>(manyOffers()); });
}

TEST_CASE("dialog sizer a dialog its own code sized and Qt's message box are left as they were",
          "[dialogsizer][A-137][S8-I-33]")
{
    ui::DialogSizer sizer;
    sizer.install(*qApp);

    tests::SelfSizedDialog sized;
    REQUIRE(ui::DialogSizer::covers(sized));
    sized.show();
    QApplication::processEvents();
    CHECK(sized.size() == QSize(220, 160));

    QMessageBox box(QMessageBox::Information, QStringLiteral("title"), QStringLiteral("text"));
    CHECK_FALSE(ui::DialogSizer::covers(box));
    ui::OptimizerDialog ours(nullptr, QStringLiteral(":standard"), core::PdfVersionTarget::Document, false, idleRunner());
    CHECK(ui::DialogSizer::covers(ours));
}

#include "tst_dialogsizer.moc"
