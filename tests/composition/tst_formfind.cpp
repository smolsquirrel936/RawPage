// tst_formfind -- Stage 9 T6 through the product's composition and the shipped engine
// (`Stage9-Forms-Testing-Guide.md` §5.3, A-15's typed half; decision D9-26).
//
//   * A value TYPED into a field on the page -- the editor the overlay puts over it, `Enter` committing it -- and
//     not saved is found by the find bar with `search/includeFields` on, as a field's hit. The value the file holds
//     is no longer found; with the fields off, nothing at all.
//
// WHAT IT DOES NOT COVER (convention 19): WHICH READING FOUND IT. After the commit the engine's document is the
// composed revision, so the engine's own field units carry the typed value too: three plants of the find bar's
// field source -- none at all, the model's units taken on the first search and kept, taken at open and kept --
// each stayed GREEN here (T6, 2026-12-29). That an open document's fields are searched from the form model and
// the engine's left out (D9-26), a password's value never a unit, and Advanced Search over a closed file are
// `tests/render/tst_searchclasses`'s (A-15 at T3, whose plant was red). The hit is not asserted to select the
// field: a find hit on a field reveals its page, and focusing the field from a hit is not in T6's plan.

#include <catch2/catch_test_macros.hpp>

#include "tests/composition/AnnotProduct.h"

#include "core/doc/FormModel.h"
#include "core/settings/Settings.h"
#include "ui/viewer/FormOverlay.h"
#include "ui/write/FindReplaceBar.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLineEdit>

using namespace rawpage;
using annot_product::Product;

namespace {

void sendKey(Product& product, Qt::Key key, Qt::KeyboardModifiers modifiers, const QString& text)
{
    QWidget* focus = QApplication::focusWidget();
    if (focus == nullptr) focus = product.view;
    QKeyEvent override(QEvent::ShortcutOverride, key, modifiers, text);
    override.ignore();
    QCoreApplication::sendEvent(focus, &override);
    QKeyEvent press(QEvent::KeyPress, key, modifiers, text);
    QCoreApplication::sendEvent(focus, &press);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers, text);
    QCoreApplication::sendEvent(focus, &release);
    QCoreApplication::processEvents();
}

// The query typed into the find bar from the page, and the search waited for -- the product's path.
std::vector<core::text::SearchHit> find(Product& product, const QString& query)
{
    ui::FindReplaceBar& bar = *product.document()->findBar();
    if (!bar.isOpen()) {
        product.view->setFocus(Qt::OtherFocusReason);
        sendKey(product, Qt::Key_F, Qt::ControlModifier, QString());
        REQUIRE(bar.isOpen());
    }
    bar.field()->setFocus(Qt::OtherFocusReason);
    bar.field()->selectAll();
    const int before = bar.searchesFinished();
    for (const QChar ch : query) sendKey(product, Qt::Key_unknown, Qt::NoModifier, QString(ch));
    QElapsedTimer timer;
    timer.start();
    while ((bar.isSearchPending() || bar.isSearching() || bar.searchesFinished() == before) && timer.elapsed() < 30000)
        product.settle();
    REQUIRE(bar.searchesFinished() > before);
    product.settle();
    return bar.hits();
}

} // namespace

TEST_CASE("a value typed into a field and not saved is found by the find bar", "[formfind][9][9-A-15]")
{
    Product product;
    core::Settings& settings = product.root->services().settings;
    settings.set(core::keys::search::includeFields, true);
    product.open("forms/every-type.pdf");
    const core::FormModel& forms = product.document()->journal()->document().forms();

    std::optional<core::WidgetRef> name;
    for (std::size_t i = 0; i < forms.fields().size(); ++i)
        if (forms.fields()[i].name == QStringLiteral("name")) name = core::WidgetRef{i, 0};
    REQUIRE(name);
    const QString saved = forms.fields()[name->field].value.first();
    REQUIRE_FALSE(saved.isEmpty());   // "Ada Lovelace", the generator's
    REQUIRE_FALSE(saved.contains(QStringLiteral("Quokka")));

    // TYPED, as a person types: the field given the keyboard on the page, the editor over it, Enter committing.
    REQUIRE(product.view->focusFormField(*name));
    QCoreApplication::processEvents();
    ui::FormFieldEditor* editor = product.view->formEditor();
    REQUIRE(editor != nullptr);
    QLineEdit* line = qobject_cast<QLineEdit*>(editor->editor());
    REQUIRE(line != nullptr);
    REQUIRE(QApplication::focusWidget() == line);
    line->selectAll();
    for (const QChar c : QStringLiteral("Quokka Lin"))
        sendKey(product, static_cast<Qt::Key>(c.toUpper().unicode()), Qt::NoModifier, QString(c));
    sendKey(product, Qt::Key_Return, Qt::NoModifier, QString());
    product.settle();
    REQUIRE(forms.fields()[name->field].value.first() == QStringLiteral("Quokka Lin"));
    REQUIRE(product.document()->journal()->canUndo());

    // FOUND, from the model: one hit, a field's.
    const std::vector<core::text::SearchHit> hits = find(product, QStringLiteral("Quokka"));
    REQUIRE(hits.size() == 1);
    CHECK(hits.front().contentClass() == core::text::ContentClass::Fields);
    // The file is unchanged on disk, and the model no longer holds what it says: the old value is not found from it.
    CHECK(find(product, saved).empty());

    // THE CONTROL: fields switched off, nothing -- the page's own text has no quokka.
    settings.set(core::keys::search::includeFields, false);
    CHECK(find(product, QStringLiteral("Quokka")).empty());
}
