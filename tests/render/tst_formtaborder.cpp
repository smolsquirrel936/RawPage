// tst_formtaborder -- Stage 9 T6, guide case A-39's model half (`Stage9-Forms-Testing-Guide.md` §5.6): the tab order
// `FormModel::tabOrder` and `FormModel::nextTabStop` give (D9-9), over the files the SHIPPED backend reads, graded against
// the generator's labels (`corpus/labels/forms-taborder-*.json`, `forms-fields-200.json`).
//
//   * The four `taborder-*` files: each page's stops, in order, are the label's `tabOrder` -- rows (`/Tabs /R`), columns
//     (`/C`), the structure tree (`/S`, the backend's own `TagTree`) and none (`/Annots` order) -- the read-only and hidden
//     fields the labels' `tabSkip` names left out.
//   * `fields-200.pdf` (ten pages, `/Tabs /R`, its `/Annots` written column by column): its label has no `tabOrder`, so
//     the order is DERIVED here from the label's rectangles by the rule the taborder labels state -- top to bottom, left
//     to right -- never from the model's own reading of them.
//   * Across pages: `Tab` from nothing visits every stop of the document in order and wraps to the first; with
//     `forms/tabAcrossPages` off it stops at the page's last; `Shift+Tab` is the same walk backwards.
//
// WHAT IT DOES NOT COVER (convention 19): the key presses that reach this walk -- the editor's `Tab`, the pane's
// `focusNextPrevChild` -- which are `tst_formoverlay`'s, over the fake backend.

#include <catch2/catch_test_macros.hpp>

#include "core/backend.h"
#include "core/doc/FormModel.h"
#include "core/doc/TagTree.h"
#include "pdf/DocumentBackendImpl.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

using namespace rawpage;

namespace {

QString corpusFile(const QString& relative)
{
    return QStringLiteral(RAWPAGE_CORPUS_DIR "/") + relative;
}

QJsonObject label(const QString& relative)
{
    QFile file(corpusFile(relative));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QJsonDocument::fromJson(file.readAll()).object();
}

struct Opened {
    pdf::DocumentBackendImpl backend;
    core::DocumentHandle handle;
    const core::FormModel* forms = nullptr;
    core::FormModel::StructureOrder structure;

    explicit Opened(const QString& relative)
    {
        auto opened = backend.open(corpusFile(relative), nullptr);
        INFO(relative.toStdString());
        REQUIRE(opened);
        handle = opened.value();
        forms = backend.forms(handle);
        REQUIRE(forms != nullptr);
        REQUIRE(forms->status());
        const core::TagTree* tags = backend.tags(handle);
        if (tags != nullptr) structure = [tags](int page) { return core::FormModel::structureOrder(*tags, page); };
    }
    ~Opened() { backend.close(handle); }

    QString nameOf(const core::WidgetRef& ref) const { return forms->fields()[ref.field].name; }

    // The page's tab stops by name, in the model's order.
    QStringList stopsOn(int page) const
    {
        QStringList out;
        for (const core::WidgetRef& ref : forms->tabOrder(page, structure))
            if (forms->isTabStop(ref)) out << nameOf(ref);
        return out;
    }

    // Every stop `Tab` visits from nothing, until it comes back to the first -- `count` steps at most.
    QStringList walk(bool forward, bool acrossPages, int startPage, int count) const
    {
        QStringList out;
        std::optional<core::WidgetRef> at;
        for (int i = 0; i < count; ++i) {
            at = forms->nextTabStop(at, startPage, forward, acrossPages, structure);
            if (!at) break;
            out << nameOf(*at);
        }
        return out;
    }
};

// A list as text, so a failure prints what differed (Catch2 cannot print a `QStringList`).
std::string text(const QStringList& list)
{
    return list.join(QStringLiteral(", ")).toStdString();
}

QStringList strings(const QJsonValue& value)
{
    QStringList out;
    for (const QJsonValue item : value.toArray()) out << item.toString();
    return out;
}

} // namespace

TEST_CASE("each page's tab stops are the label's order on every /Tabs kind", "[formtaborder][9][9-A-39]")
{
    for (const QString& kind : {QStringLiteral("rows"), QStringLiteral("columns"), QStringLiteral("manual"), QStringLiteral("structure")}) {
        const QString file = QStringLiteral("forms/taborder-%1.pdf").arg(kind);
        INFO(file.toStdString());
        const QJsonObject want = label(QStringLiteral("labels/forms-taborder-%1.json").arg(kind));
        Opened doc(file);
        const QJsonArray pages = want.value(QStringLiteral("tabOrder")).toArray();
        REQUIRE(pages.size() == 3);
        QStringList whole;
        for (int page = 0; page < pages.size(); ++page) {
            INFO("page " << page + 1);
            const QStringList expected = strings(pages[page]);
            CHECK(text(doc.stopsOn(page)) == text(expected));
            whole << expected;
        }
        // THE WHOLE DOCUMENT: Tab from nothing visits every page's stops in order, then wraps to the first.
        const QStringList visited = doc.walk(true, true, 0, static_cast<int>(whole.size()) + 1);
        REQUIRE(visited.size() == whole.size() + 1);
        CHECK(text(visited.mid(0, whole.size())) == text(whole));
        CHECK(visited.back() == whole.front());
        // Shift+Tab from nothing on page 1: page 1's stops backwards from its last, then page 3's and page 2's -- the
        // walk starts on the page the person is on and wraps backwards past the document's start.
        QStringList backwards;
        for (const int page : {0, 2, 1}) {
            QStringList stops = strings(pages[page]);
            std::reverse(stops.begin(), stops.end());
            backwards << stops;
        }
        CHECK(text(doc.walk(false, true, 0, static_cast<int>(whole.size()))) == text(backwards));
        // `forms/tabAcrossPages` off: page 1's stops, and then nothing.
        CHECK(text(doc.walk(true, false, 0, 50)) == text(strings(pages[0])));
    }
}

TEST_CASE("the skipped fields are the label's: read-only and hidden", "[formtaborder][9][9-A-39]")
{
    const QJsonObject want = label(QStringLiteral("labels/forms-taborder-rows.json"));
    Opened doc(QStringLiteral("forms/taborder-rows.pdf"));
    // THE CONTROL (convention 7): page 1 holds nine widgets and its order seven -- the two left out are on the page, so
    // the case could fail by listing them.
    REQUIRE(doc.forms->widgetsOn(0).size() == 9);
    QStringList skipped;
    for (const core::WidgetRef& ref : doc.forms->widgetsOn(0))
        if (!doc.forms->isTabStop(ref)) skipped << doc.nameOf(ref);
    skipped.sort();
    // The label states them in a sentence: "page1.r2c2 is read-only and page1.r3c1 hidden".
    const QString sentence = want.value(QStringLiteral("skipped")).toString();
    INFO("model skips " << skipped.join(QStringLiteral(", ")).toStdString() << "; label: " << sentence.toStdString());
    REQUIRE(skipped == QStringList({QStringLiteral("page1.r2c2"), QStringLiteral("page1.r3c1")}));
    for (const QString& name : skipped) CHECK(sentence.contains(name));
}

TEST_CASE("Tab through fields-200 visits rows top to bottom, left to right on every page", "[formtaborder][9][9-A-39]")
{
    const QJsonObject want = label(QStringLiteral("labels/forms-fields-200.json"));
    Opened doc(QStringLiteral("forms/fields-200.pdf"));
    const int pages = want.value(QStringLiteral("pages")).toInt();
    REQUIRE(pages == 10);

    // THE EXPECTED ORDER, from the label's rectangles: every widget of every field, by page, by top (descending), then
    // by left. Read-only and hidden widgets are no stops -- the label's flags say which.
    struct Placed {
        QString name;
        double top = 0.0, left = 0.0;
    };
    std::vector<std::vector<Placed>> byPage(static_cast<std::size_t>(pages));
    for (const QJsonValue value : want.value(QStringLiteral("fields")).toArray()) {
        const QJsonObject field = value.toObject();
        if ((field.value(QStringLiteral("flags")).toInteger() & 1) != 0) continue;   // read-only
        if (field.value(QStringLiteral("type")).toString() == QLatin1String("signature")) continue;
        for (const QJsonValue widgetValue : field.value(QStringLiteral("widgets")).toArray()) {
            const QJsonObject widget = widgetValue.toObject();
            if ((widget.value(QStringLiteral("annotationFlags")).toInteger() & (2 | 32)) != 0) continue;   // hidden, no view
            const QJsonArray rect = widget.value(QStringLiteral("rect")).toArray();
            const int page = widget.value(QStringLiteral("page")).toInt();
            REQUIRE(page >= 0);
            REQUIRE(page < pages);
            byPage[static_cast<std::size_t>(page)].push_back(
                Placed{field.value(QStringLiteral("name")).toString(), std::max(rect[1].toDouble(), rect[3].toDouble()),
                       std::min(rect[0].toDouble(), rect[2].toDouble())});
        }
    }
    QStringList whole;
    int differs = 0;
    for (int page = 0; page < pages; ++page) {
        std::vector<Placed>& placed = byPage[static_cast<std::size_t>(page)];
        std::stable_sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) {
            if (a.top != b.top) return a.top > b.top;
            return a.left < b.left;
        });
        QStringList expected;
        for (const Placed& p : placed) expected << p.name;
        INFO("page " << page + 1);
        CHECK(text(doc.stopsOn(page)) == text(expected));
        whole << expected;
        // THE CONTROL (rule 7 of the guide): the /Annots order is column by column, so a model that ignored /Tabs would
        // differ here on every page.
        QStringList annots;
        for (const core::WidgetRef& ref : doc.forms->widgetsOn(page))
            if (doc.forms->isTabStop(ref)) annots << doc.nameOf(ref);
        if (annots != expected) ++differs;
    }
    CHECK(differs == pages);
    REQUIRE(whole.size() >= 200);
    const QStringList visited = doc.walk(true, true, 0, static_cast<int>(whole.size()) + 1);
    REQUIRE(visited.size() == whole.size() + 1);
    CHECK(text(visited.mid(0, whole.size())) == text(whole));
    CHECK(visited.back() == whole.front());
    // From page 4 with nothing focused: page 4's first stop, and Tab across the document's end comes round to page 1.
    const QStringList fromFour = doc.walk(true, true, 3, static_cast<int>(whole.size()));
    REQUIRE_FALSE(fromFour.isEmpty());
    CHECK(fromFour.front() == byPage[3].front().name);
}
