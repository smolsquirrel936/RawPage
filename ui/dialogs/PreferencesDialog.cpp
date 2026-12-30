#include "ui/dialogs/PreferencesDialog.h"

#include "core/Log.h"
#include "core/settings/AutoCompleteHistory.h"
#include "ui/dialogs/SettingsPage.h"
#include "ui/dialogs/ShortcutsPage.h"
#include "ui/dialogs/ToolDefaultsEditor.h"
#include "ui/shell/Catalog.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace rawpage::ui {
namespace {

using core::LogSubsystem;
using core::SettingsGroup;

// The page's own name in the list on the left. The KEY is derived by `catalog::settingsGroupKey`
// rather than built here, so that `--dump-ui-strings` and this list cannot spell it differently --
// see that function's comment. A page added to `shippedPages()` needs one catalog entry and no
// second name anywhere.
QString groupLabel(SettingsGroup group)
{
    return catalog::translate(catalog::settingsGroupKey(group));
}

} // namespace

const std::vector<SettingsGroup>& PreferencesDialog::shippedPages()
{
    // THE ONE PLACE A PAGE IS ADDED. Everything else -- the list entry, the stacked widget, the
    // rows on the page -- follows from this list and from `SettingsKeys.def`. See the header for
    // why these nine and not the other 17.
    static const std::vector<SettingsGroup> pages{
        SettingsGroup::General,

        // S3 T12. `documents/recoveryDir` and `documents/warnOnRepairedSave` (D3-9) beside Stage 1's
        // `recentCount` and `recentPinned`, which had been declared in this group with no page since
        // Stage 1. Placed second, where `SettingsGroup` and Features.md §9.1 put it. Six of 26 groups ship.
        SettingsGroup::Documents,

        // S2 T15. Two rows in this list and sixteen in `SettingsKeys.def` are the WHOLE of the
        // Preferences work for them -- `SettingsPage` builds one typed editor per declared key
        // (convention 17), so there is no widget code per setting and no second list saying which
        // key belongs to which page. Five of 26 groups shipped then.
        SettingsGroup::PageDisplay,

        // S4 T8. The `UnitsAndGuides` group has existed in `SettingsGroup` since Stage 1 with no
        // keys in it; the eleven `units/*` rows fill it, and this ONE LINE is the whole of the
        // page (convention 17). **Seven of 26 groups ship.** Placed where `SettingsGroup` and
        // `Features.md` §9.1 put it: beside the other page-appearance pages rather than at the end.
        SettingsGroup::UnitsAndGuides,

        // S4 T10. The `FullScreen` group, empty in `SettingsGroup` since Stage 1, filled by the
        // five `fullScreen/*` rows (D4-5). **Eight of 26 groups ship.** Beside Units & Guides for
        // the same reason: `SettingsGroup` and `Features.md` §9.1 both put it with the other
        // page-appearance pages rather than at the end.
        SettingsGroup::FullScreen,

        // S6 T8. The `Commenting` group, empty in `SettingsGroup` since Stage 1, filled by `commenting/stickyTool`
        // and `commenting/popupBehaviour` (D6-13) -- and, below their rows, the per-tool editor of the
        // `commenting/default<Property>.<tool>` family, which is a family and not rows. **Eleven of 26 groups
        // ship.** Between Full Screen and Identity, where `Features.md` §9.1 puts it.
        SettingsGroup::Commenting,

        // S9 T6 (D9-10, D9-11). The `Forms` group, empty in `SettingsGroup` since Stage 1, filled by the eight `forms/*`
        // display and auto-complete rows -- and, under them, the button that clears auto-complete's history, which is an
        // Internal key and has no row. **Fourteen of 26 groups ship.** Between Commenting and Identity, where
        // `Features.md` §9.1 puts it.
        SettingsGroup::Forms,

        // S6 T6. The `Identity` group, empty in `SettingsGroup` since Stage 1, filled by the three
        // `identity/*` rows (D6-13): who a comment is by. **Ten of 26 groups ship.** After Full Screen,
        // where `Features.md` §9.1 puts it (Commenting and Forms, between them there, ship later).
        SettingsGroup::Identity,

        // S6 T12. The `Measuring` group, empty in `SettingsGroup` since Stage 1, filled by the five `measuring/*`
        // rows (D6-13, D6-14): the scale, its unit and decimals, snapping to paths, the reading in the comment.
        // **Twelve of 26 groups ship.** After Identity, where `Features.md` §9.1 puts it.
        SettingsGroup::Measuring,

        // S5 T6. The `Search` group, empty in `SettingsGroup` since Stage 1, filled by the ten
        // `search/*` rows (D5-20). **Nine of 26 groups ship.** After the page-appearance pages and
        // before Performance & Cache, which is where `Features.md` §9.1 puts it relative to both.
        SettingsGroup::Search,

        // S8 T12. The `ConvertFromPdf` group, empty in `SettingsGroup` since Stage 1, filled by the three
        // `convertFrom/export*` rows (D8-22, D8-33): what a picture export offers first. **Thirteen of 26 groups ship.**
        // After Search and before Performance & Cache, where `SettingsGroup` and `Features.md` §9.1 put it.
        SettingsGroup::ConvertFromPdf,

        // S9 T7 (D9-13 ... D9-15). The `JavaScript` group, empty in `SettingsGroup` since Stage 1, filled by
        // `javascript/enableFormScripts` and `javascript/warnBlockedScript`. **Fifteen of 26 groups ship.** After Convert
        // from PDF and before Performance & Cache, where `SettingsGroup` and `Features.md` §9.1 put it.
        SettingsGroup::JavaScript,

        SettingsGroup::PerformanceAndCache,

        SettingsGroup::Logging,
        SettingsGroup::Shortcuts,
    };
    return pages;
}

PreferencesDialog::PreferencesDialog(const app::Services& services, QWidget* parent)
    : QDialog(parent), services_(services)
{
    setObjectName(QStringLiteral("preferencesDialog"));
    setWindowTitle(catalog::translate(catalog::key::PrefsWindowTitle));

    auto* column = new QVBoxLayout(this);

    auto* body = new QHBoxLayout;
    pageList_ = new QListWidget(this);
    pageList_->setObjectName(QStringLiteral("preferencesPageList"));
    body->addWidget(pageList_);

    pageStack_ = new QStackedWidget(this);
    pageStack_->setObjectName(QStringLiteral("preferencesPageStack"));
    body->addWidget(pageStack_, 1);
    column->addLayout(body, 1);

    for (const SettingsGroup group : shippedPages()) {
        pageList_->addItem(groupLabel(group));
        order_.push_back(group);

        // Shortcuts is the one page that is not a list of settings keys: its subject is
        // `KeyBindingStore`, and the `shortcuts/<context>/<action>` family is declared as a FAMILY
        // rather than as rows (D1-10), so a generated page would have found nothing to show.
        if (group == SettingsGroup::Shortcuts) {
            shortcuts_ = new ShortcutsPage(services_.settings, services_.keyBindings, this);
            pageStack_->addWidget(shortcuts_);
            continue;
        }

        auto* page = new SettingsPage(services_.settings, group, this);
        pages_.emplace(group, page);

        // S6 T8: the Commenting page is its generated rows AND the tools' defaults, one under the other.
        if (group == SettingsGroup::Commenting) {
            auto* holder = new QWidget(this);
            auto* stack = new QVBoxLayout(holder);
            stack->setContentsMargins(0, 0, 0, 0);
            stack->addWidget(page);
            toolDefaults_ = new ToolDefaultsEditor(services_.settings, holder);
            stack->addWidget(toolDefaults_);
            stack->addStretch(1);
            pageStack_->addWidget(holder);
            continue;
        }
        // S9 T6 (D9-11): the Forms page is its generated rows AND auto-complete's Clear -- what it remembers is what
        // people typed into forms, and removing it is one press, whether or not auto-complete is on now.
        if (group == SettingsGroup::Forms) {
            auto* holder = new QWidget(this);
            auto* stack = new QVBoxLayout(holder);
            stack->setContentsMargins(0, 0, 0, 0);
            stack->addWidget(page);
            auto* row = new QHBoxLayout;
            clearHistory_ = new QPushButton(catalog::translate(catalog::key::PrefsFormsClearHistory), holder);
            clearHistory_->setObjectName(QStringLiteral("prefsFormsClearHistory"));
            auto* cleared = new QLabel(holder);
            cleared->setObjectName(QStringLiteral("prefsFormsHistoryState"));
            const auto sayCount = [this, cleared] {
                const int count = static_cast<int>(services_.settings.get(core::keys::forms::autoCompleteHistory).size());
                cleared->setText(catalog::translate(catalog::key::PrefsFormsHistoryCount).arg(count));
                clearHistory_->setEnabled(count > 0);
            };
            connect(clearHistory_, &QPushButton::clicked, this, [this, sayCount] {
                core::AutoCompleteHistory::clear(services_.settings);
                sayCount();
            });
            sayCount();
            row->addWidget(clearHistory_);
            row->addWidget(cleared, 1);
            stack->addLayout(row);
            stack->addStretch(1);
            pageStack_->addWidget(holder);
            continue;
        }
        pageStack_->addWidget(page);
    }

    connect(pageList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0) pageStack_->setCurrentIndex(row);
    });

    // --- The buttons ---------------------------------------------------------------------------
    // Close and Restore Defaults, and no OK / Cancel / Apply. See the header: there is nothing for
    // Apply to do when every change has already applied, and there is nothing Cancel could undo
    // without a transaction `core::Settings` deliberately does not have.
    auto* buttons = new QDialogButtonBox(this);
    buttons->setObjectName(QStringLiteral("preferencesButtons"));

    QPushButton* restore = buttons->addButton(
        catalog::translate(catalog::key::PrefsButtonRestoreDefaults),
        QDialogButtonBox::ResetRole);
    restore->setObjectName(QStringLiteral("preferencesRestoreDefaults"));

    QPushButton* close = buttons->addButton(
        catalog::translate(catalog::key::PrefsButtonClose), QDialogButtonBox::AcceptRole);
    close->setObjectName(QStringLiteral("preferencesClose"));

    connect(restore, &QPushButton::clicked, this, [this] { restoreCurrentPageDefaults(); });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    column->addWidget(buttons);

    if (pageList_->count() > 0) pageList_->setCurrentRow(0);
}

PreferencesDialog::~PreferencesDialog() = default;

void PreferencesDialog::showPage(SettingsGroup group)
{
    for (std::size_t i = 0; i < order_.size(); ++i) {
        if (order_[i] != group) continue;
        pageList_->setCurrentRow(static_cast<int>(i));
        return;
    }
}

SettingsGroup PreferencesDialog::currentPage() const
{
    const int row = pageList_ ? pageList_->currentRow() : -1;
    if (row < 0 || row >= static_cast<int>(order_.size())) return SettingsGroup::General;
    return order_[static_cast<std::size_t>(row)];
}

SettingsPage* PreferencesDialog::settingsPage(SettingsGroup group) const
{
    const auto it = pages_.find(group);
    return it == pages_.end() ? nullptr : it->second;
}

void PreferencesDialog::restoreCurrentPageDefaults()
{
    // THE PAGE, not the whole preference set. §9.1 asks for both; the second one is a destructive
    // action that needs a confirmation, and a confirmation is a modal question this stage has no
    // reason to ask -- Stage 14 owns the full surface.
    const SettingsGroup group = currentPage();
    if (group == SettingsGroup::Shortcuts) {
        if (shortcuts_) shortcuts_->restoreDefaults();
        return;
    }
    if (SettingsPage* page = settingsPage(group)) page->restoreDefaults();
    if (group == SettingsGroup::Commenting && toolDefaults_ != nullptr) toolDefaults_->restoreDefaults();
}

} // namespace rawpage::ui
