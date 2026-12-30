// ui/viewer/FormOverlay -- implementation. Stage 9 T6. The header says what is drawn, and why over the tiles.

#include "ui/viewer/FormOverlay.h"

#include "core/cmd/Command.h"
#include "core/cmd/commands/FormCommands.h"
#include "core/doc/Annotation.h"
#include "core/render/PagePresentation.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QCompleter>
#include <QFocusEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QStringListModel>
#include <QTimer>
#include <QValidator>

#include <algorithm>
#include <cmath>
#include <utility>

namespace rawpage::ui {
namespace {

using core::FieldType;
using core::FormField;
using core::WidgetRef;

bool hiddenWidget(const core::FieldWidget& widget)
{
    return (widget.annotationFlags & (core::AnnotationFlag::Hidden | core::AnnotationFlag::NoView)) != 0;
}

// `/DA`'s size -- the number before `Tf`; 0 (auto) or none: nullopt.
std::optional<double> daSize(const QString& da)
{
    static const QRegularExpression size(QStringLiteral("([0-9]*\\.?[0-9]+)\\s+Tf"));
    const QRegularExpressionMatch match = size.match(da);
    if (!match.hasMatch()) return std::nullopt;
    bool ok = false;
    const double value = match.captured(1).toDouble(&ok);
    if (!ok || value <= 0.0) return std::nullopt;
    return value;
}

// `/MK /BG` as a colour: one component grey, three RGB, four CMYK; none: white paper.
QColor backgroundOf(const core::WidgetLook& look)
{
    const std::vector<double>& c = look.background;
    const auto unit = [](double v) { return std::clamp(v, 0.0, 1.0); };
    if (c.size() == 1) return QColor::fromRgbF(unit(c[0]), unit(c[0]), unit(c[0]));
    if (c.size() == 3) return QColor::fromRgbF(unit(c[0]), unit(c[1]), unit(c[2]));
    if (c.size() == 4) return QColor::fromCmykF(unit(c[0]), unit(c[1]), unit(c[2]), unit(c[3]));
    return QColor(Qt::white);
}

QString bullets(const QString& text)
{
    return QString(static_cast<qsizetype>(text.toUcs4().size()), QChar(0x2022));
}

// The text a field's value is drawn as while the page catches up: its recorded display, else its own text; a list box's
// choices; a button's state is drawn, not written.
QString valueText(const FormField& field)
{
    if (field.display) return *field.display;
    if (field.type == FieldType::ListBox) {
        QStringList shown;
        for (const int index : field.selected) {
            if (index >= 0 && index < static_cast<int>(field.options.size())) {
                const core::FieldOption& option = field.options[static_cast<std::size_t>(index)];
                shown << (option.display.isEmpty() ? option.exportValue : option.display);
            }
        }
        return shown.join(QStringLiteral(", "));
    }
    return field.displayText();
}

bool isEnterKey(int key)
{
    return key == Qt::Key_Return || key == Qt::Key_Enter;
}

} // namespace

// =====================================================================================================================
// FormOverlay
// =====================================================================================================================

FormOverlay::FormOverlay(QObject* parent) : QObject(parent) {}

FormOverlay::~FormOverlay() = default;

void FormOverlay::setForms(const core::FormModel* forms, core::Revision revision)
{
    forms_ = forms;
    revision_ = revision;
    focused_.reset();
    host_ = nullptr;
    passwords_.clear();
    waiting_.clear();
    pending_.clear();
    snapshot();
    emit focusChanged();
    emit changed();
}

QStringList FormOverlay::suggestionsFor(const FormField& field) const
{
    return suggestions_ ? suggestions_(field) : QStringList{};
}

void FormOverlay::setDisplay(const Display& display)
{
    if (display_ == display) return;
    display_ = display;
    emit changed();
}

bool FormOverlay::isFillable() const
{
    return forms_ != nullptr && !forms_->fields().empty() && static_cast<bool>(forms_->status());
}

const FormField* FormOverlay::focusedField() const
{
    if (!focused_ || forms_ == nullptr || focused_->field >= forms_->fields().size()) return nullptr;
    return &forms_->fields()[focused_->field];
}

int FormOverlay::focusedPage() const
{
    const FormField* field = focusedField();
    if (field == nullptr || focused_->widget >= field->widgets.size()) return -1;
    return field->widgets[focused_->widget].page;
}

std::optional<core::PdfRect> FormOverlay::focusedRect() const
{
    const FormField* field = focusedField();
    if (field == nullptr || focused_->widget >= field->widgets.size()) return std::nullopt;
    const core::FieldWidget& widget = field->widgets[focused_->widget];
    if (!widget.hasRect) return std::nullopt;
    return widget.rect;
}

bool FormOverlay::focus(const WidgetRef& ref, const void* host)
{
    if (forms_ == nullptr || !forms_->isTabStop(ref)) return false;
    const bool same = focused_ && *focused_ == ref && host_ == host;
    if (!same && focused_) emit aboutToMoveFocus();
    // The commit just made may have changed the form: the widget asked for must still be a stop.
    if (!same && !forms_->isTabStop(ref)) return false;
    focused_ = ref;
    host_ = host;
    if (!same) {
        emit focusChanged();
        emit changed();
    }
    return true;
}

void FormOverlay::clearFocus()
{
    if (!focused_) return;
    emit aboutToMoveFocus();
    focused_.reset();
    host_ = nullptr;
    emit focusChanged();
    emit changed();
}

bool FormOverlay::advance(bool forward, int startPage, const void* host)
{
    if (forms_ == nullptr) return false;
    if (focused_) emit aboutToMoveFocus();
    const std::optional<WidgetRef> next =
        forms_->nextTabStop(focused_, startPage, forward, display_.tabAcrossPages, structure_);
    if (!next) return false;
    return focus(*next, host);
}

std::optional<QRectF> FormOverlay::widgetRect(const Viewport& view, const WidgetRef& ref) const
{
    if (forms_ == nullptr || ref.field >= forms_->fields().size()) return std::nullopt;
    const FormField& field = forms_->fields()[ref.field];
    if (ref.widget >= field.widgets.size()) return std::nullopt;
    const core::FieldWidget& widget = field.widgets[ref.widget];
    if (!widget.hasRect || widget.page < 0) return std::nullopt;
    return AnnotationOverlay::widgetRectOf(view, widget.page, widget.rect);
}

std::optional<WidgetRef> FormOverlay::widgetAt(const Viewport& view, QPointF position) const
{
    if (forms_ == nullptr || view.layout == nullptr) return std::nullopt;
    for (const core::render::PageSlot& slot : view.layout->slotsIntersecting(view.visible)) {
        const std::vector<WidgetRef>& onPage = forms_->widgetsOn(slot.pageIndex);
        // The LAST in /Annots order is drawn on top, so it is the one under the pointer.
        for (auto it = onPage.rbegin(); it != onPage.rend(); ++it) {
            const core::FieldWidget& widget = forms_->fields()[it->field].widgets[it->widget];
            if (hiddenWidget(widget)) continue;
            const std::optional<QRectF> rect = widgetRect(view, *it);
            if (rect && rect->contains(position)) return *it;
        }
    }
    return std::nullopt;
}

double FormOverlay::textPixels(const Viewport& view, const WidgetRef& ref) const
{
    const std::optional<QRectF> rect = widgetRect(view, ref);
    if (!rect) return 12.0;
    const FormField& field = forms_->fields()[ref.field];
    const core::FieldWidget& widget = field.widgets[ref.widget];
    const double heightPt = std::max(1.0, widget.rect.size.height);
    const double scale = rect->height() / heightPt;
    const double points = daSize(widget.look.da.isEmpty() ? field.da : widget.look.da).value_or(heightPt * 0.7);
    // A multiline or list field's auto size is a line's, not the box's.
    const bool tall = (field.flags & core::FieldFlag::Multiline) != 0 || field.type == FieldType::ListBox;
    const double autoPoints = tall ? 12.0 : points;
    return (daSize(widget.look.da.isEmpty() ? field.da : widget.look.da) ? points : autoPoints) * scale;
}

std::optional<WidgetRef> FormOverlay::firstWidgetOf(const core::FieldId& id) const
{
    if (forms_ == nullptr) return std::nullopt;
    const std::optional<std::size_t> index = forms_->find(id);
    if (!index) return std::nullopt;
    const FormField& field = forms_->fields()[*index];
    std::optional<WidgetRef> first;
    for (std::size_t w = 0; w < field.widgets.size(); ++w) {
        const WidgetRef ref{*index, w};
        if (forms_->isTabStop(ref)) return ref;
        if (!first && field.widgets[w].page >= 0) first = ref;
    }
    return first;
}

QString FormOverlay::passwordText(const core::FieldId& id) const
{
    const auto it = passwords_.find(id);
    return it == passwords_.end() ? QString() : it->second;
}

QString FormOverlay::editorText() const
{
    const FormField* field = focusedField();
    if (field == nullptr) return QString();
    if (field->isPassword()) return passwordText(field->id);
    if (const auto pending = pending_.find(field->id); pending != pending_.end()) return pending->second;
    if (field->type == FieldType::ComboBox) return field->displayText();
    QString text = field->value.first();
    // A multiline value written with the PDF's line ends is edited with Qt's.
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text;
}

core::Status FormOverlay::run(std::size_t index, core::FieldValue value)
{
    if (!runner_) {
        const core::Error why{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
        emit refused(why);
        return why;
    }
    const FormField& field = forms_->fields()[index];
    const QString name = field.name;
    core::FieldValueChange change;
    change.id = field.id;
    change.value = std::move(value);
    auto command = std::make_unique<core::SetFieldValuesCommand>(std::vector<core::FieldValueChange>{change});
    const core::SetFieldValuesCommand* made = command.get();
    const core::Status status = runner_(std::move(command));
    if (!status) {
        emit refused(status.error());
        return status;
    }
    // The journal keeps the command it ran: its own count of rich-text fields filled plainly is the one to say (D9-12).
    if (made->richTextDropped() > 0) emit richTextDropped(name);
    return status;
}

std::optional<core::Status> FormOverlay::offer(std::size_t index, const core::FieldValue& value, const QString& shown)
{
    if (!committer_) return std::nullopt;
    const core::FieldId id = forms_->fields()[index].id;
    // PENDING FIRST: a window that answers at once -- no script thread -- settles it inside the call.
    pending_[id] = shown;
    if (!committer_(index, value, shown)) {
        pending_.erase(id);
        return std::nullopt;
    }
    emit changed();
    return core::Status{};
}

void FormOverlay::settle(const core::FieldId& id)
{
    if (pending_.erase(id) == 0) return;
    emit valueSettled(id);
    emit changed();
}

FormOverlay::KeystrokeVerdict FormOverlay::keystroke(const Keystroke& keystroke, Later later)
{
    if (!keystroker_ || !focused_) return KeystrokeVerdict{true, keystroke.change};
    return keystroker_(focused_->field, keystroke, std::move(later));
}

core::Status FormOverlay::commitText(const QString& text)
{
    const FormField* field = focusedField();
    if (field == nullptr || (field->type != FieldType::Text && field->type != FieldType::ComboBox))
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.form.fieldNotFillable"), QString()};
    if (field->isPassword()) {
        // D9-5: the session's, never a command.
        passwords_[field->id] = text;
        emit changed();
        return core::Status{};
    }
    const core::FieldValue value = core::typedValue(*field, text);
    if (value == field->value) return core::Status{};
    const FormField before = *field;
    const std::optional<core::Status> offered = offer(focused_->field, value, text);
    const core::Status status = offered ? *offered : run(focused_->field, value);
    if (status) emit committedText(before, text);
    return status;
}

core::Status FormOverlay::commitChoices(std::vector<int> indices)
{
    const FormField* field = focusedField();
    if (field == nullptr || field->type != FieldType::ListBox)
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.form.fieldNotFillable"), QString()};
    const core::FieldValue value = core::chosenValue(*field, std::move(indices));
    if (value == field->value) return core::Status{};
    if (const std::optional<core::Status> offered = offer(focused_->field, value, value.items.join(QLatin1Char('\n'))))
        return *offered;
    return run(focused_->field, value);
}

void FormOverlay::hover(const std::optional<WidgetRef>& ref)
{
    if (hovered_ == ref) return;
    const std::optional<WidgetRef> left = std::exchange(hovered_, ref);
    if (left) emit widgetTriggered(*left, QStringLiteral("X"));
    if (ref) emit widgetTriggered(*ref, QStringLiteral("E"));
}

void FormOverlay::press(const WidgetRef& ref)
{
    pressed_ = ref;
    emit widgetTriggered(ref, QStringLiteral("D"));
}

bool FormOverlay::release(const std::optional<WidgetRef>& ref)
{
    if (!pressed_) return false;
    const WidgetRef down = *std::exchange(pressed_, std::nullopt);
    if (ref && *ref == down) {
        emit widgetTriggered(down, QStringLiteral("U"));
        emit widgetTriggered(down, QStringLiteral("A"));
    }
    return true;
}

core::Status FormOverlay::toggle(const WidgetRef& ref)
{
    if (forms_ == nullptr || ref.field >= forms_->fields().size() || !forms_->isTabStop(ref))
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.form.fieldNotFillable"), QString()};
    const FormField& field = forms_->fields()[ref.field];
    // S9 T7: a push button holds no value -- its press is what its scripts are for, and the window runs them.
    if (field.type == FieldType::PushButton) {
        emit buttonPressed(ref);
        return core::Status{};
    }
    if (field.type != FieldType::CheckBox && field.type != FieldType::RadioButton)
        return core::Error{core::ErrorCode::Unavailable, QLatin1String("error.form.fieldNotFillable"), field.name};
    const core::FieldValue value = core::toggledValue(field, static_cast<int>(ref.widget));
    if (value == field.value) return core::Status{};
    if (const std::optional<core::Status> offered = offer(ref.field, value, value.first())) return *offered;
    return run(ref.field, value);
}

core::Status FormOverlay::commitScriptValues(std::vector<core::FieldValueChange> changes)
{
    if (forms_ == nullptr) return core::Status{};
    // A field the model no longer has -- the answer was computed over a snapshot, and a command ran since -- is left out,
    // as is a value it already holds: the command says what changed, and nothing else (D9-4).
    std::vector<core::FieldValueChange> kept;
    for (core::FieldValueChange& change : changes) {
        const std::optional<std::size_t> index = forms_->find(change.id);
        if (!index) continue;
        const FormField& field = forms_->fields()[*index];
        // A value it holds is no change -- and asks no `fits`, so a push button's or a read-only field's properties
        // still go (T9); properties it holds are none either.
        if (change.value && field.value == *change.value && !change.display) change.value.reset();
        if (!change.properties.isEmpty() && core::withProperties(field, change.properties) == field) change.properties = {};
        if (!change.value && change.properties.isEmpty() && (!change.display || field.display == change.display)) continue;
        if (!change.value && change.properties.isEmpty()) change.value = field.value;   // a display alone: the value it draws
        kept.push_back(std::move(change));
    }
    if (kept.empty()) return core::Status{};
    if (!runner_) {
        const core::Error why{core::ErrorCode::Unavailable, QLatin1String("error.command.noSink"), QString()};
        emit refused(why);
        return why;
    }
    const core::Status status = runner_(std::make_unique<core::SetFieldValuesCommand>(std::move(kept)));
    if (!status) emit refused(status.error());
    return status;
}

QString FormOverlay::shownKey(const FormField& field) const
{
    QString key = QString::number(static_cast<int>(field.value.form)) + QLatin1Char('\x1f') + field.value.items.join(QLatin1Char('\x1e'));
    key += QLatin1Char('\x1f') + (field.display ? *field.display : QStringLiteral("\x1d"));
    for (const core::FieldWidget& widget : field.widgets) key += QLatin1Char('\x1f') + widget.state;
    return key;
}

void FormOverlay::snapshot()
{
    shown_.clear();
    if (forms_ == nullptr) return;
    for (const FormField& field : forms_->fields()) shown_[field.id] = shownKey(field);
}

void FormOverlay::modelChanged(core::Revision revision)
{
    if (forms_ == nullptr) return;
    std::map<core::FieldId, QString> now;
    for (const FormField& field : forms_->fields()) {
        QString key = shownKey(field);
        const auto before = shown_.find(field.id);
        if (before != shown_.end() && before->second != key) waiting_[field.id] = revision;
        now.emplace(field.id, std::move(key));
    }
    shown_ = std::move(now);
    revision_ = revision;
    if (focused_) {
        const FormField* field = focusedField();
        if (field == nullptr || focused_->widget >= field->widgets.size() || !forms_->isTabStop(*focused_)) {
            focused_.reset();
            host_ = nullptr;
            emit focusChanged();
        }
    }
    emit changed();
}

QString FormOverlay::tooltipFor(const WidgetRef& ref) const
{
    if (forms_ == nullptr || ref.field >= forms_->fields().size()) return QString();
    const FormField& field = forms_->fields()[ref.field];
    return field.tooltip.isEmpty() ? field.name : field.tooltip;
}

void FormOverlay::paint(QPainter& painter, const Viewport& view, const PageShows& shows, bool editorShown) const
{
    lastDrawn_.clear();
    lastHighlighted_ = 0;
    lastRequired_ = 0;
    lastFocusRect_ = false;
    if (forms_ == nullptr || forms_->fields().empty() || view.layout == nullptr) return;

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    const std::vector<core::render::PageSlot> pagesShown = view.layout->slotsIntersecting(view.visible);

    // 1. THE HIGHLIGHT, multiplied onto the page, and the required fields' borders (D9-10).
    if (display_.highlight) {
        const QColor highlight = display_.highlightColour.isValid() ? display_.highlightColour : QColor(0xCC, 0xD7, 0xFF);
        const QColor required = display_.requiredColour.isValid() ? display_.requiredColour : QColor(0xFF, 0x00, 0x00);
        for (const core::render::PageSlot& slot : pagesShown) {
            for (const WidgetRef& ref : forms_->widgetsOn(slot.pageIndex)) {
                const FormField& field = forms_->fields()[ref.field];
                if (hiddenWidget(field.widgets[ref.widget])) continue;
                const std::optional<QRectF> rect = widgetRect(view, ref);
                if (!rect) continue;
                painter.setCompositionMode(QPainter::CompositionMode_Multiply);
                painter.fillRect(*rect, highlight);
                painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
                ++lastHighlighted_;
                if (field.isRequired()) {
                    painter.setPen(QPen(required, 1.0));
                    painter.setBrush(Qt::NoBrush);
                    painter.drawRect(rect->adjusted(0.5, 0.5, -0.5, -0.5));
                    ++lastRequired_;
                }
            }
        }
    }

    // 2. VALUES THE PAGE DOES NOT SHOW YET (D9-8), AND THE PASSWORDS' BULLETS (D9-5).
    for (const core::render::PageSlot& slot : pagesShown) {
        for (const WidgetRef& ref : forms_->widgetsOn(slot.pageIndex)) {
            const FormField& field = forms_->fields()[ref.field];
            const core::FieldWidget& widget = field.widgets[ref.widget];
            if (hiddenWidget(widget)) continue;
            if (editorShown && focused_ && *focused_ == ref) continue;   // the editor draws its own value
            const auto waiting = waiting_.find(field.id);
            const auto pending = pending_.find(field.id);
            // S9 T8: a value committed to the window and not yet answered is drawn as a waiting one is -- as typed.
            const bool pends = pending != pending_.end() && field.type != FieldType::CheckBox && field.type != FieldType::RadioButton;
            const bool waits = pends || (waiting != waiting_.end() && !(shows && shows(slot.pageIndex, waiting->second)));
            const bool password = field.isPassword() && !passwordText(field.id).isEmpty();
            if (!waits && !password) continue;
            const std::optional<QRectF> rect = widgetRect(view, ref);
            if (!rect || rect->isEmpty()) continue;

            painter.fillRect(rect->adjusted(1.0, 1.0, -1.0, -1.0), backgroundOf(widget.look));
            if (field.type == FieldType::CheckBox || field.type == FieldType::RadioButton) {
                const bool on = !widget.state.isEmpty() && widget.state != QLatin1String("Off");
                if (on) {
                    painter.setRenderHint(QPainter::Antialiasing, true);
                    painter.setPen(QPen(Qt::black, std::max(1.0, rect->height() / 10.0)));
                    const QRectF mark = rect->adjusted(rect->width() * 0.2, rect->height() * 0.2, -rect->width() * 0.2,
                                                       -rect->height() * 0.2);
                    if (field.type == FieldType::RadioButton) {
                        painter.setBrush(Qt::black);
                        painter.drawEllipse(mark);
                    } else {
                        QPainterPath tick;
                        tick.moveTo(mark.left(), mark.center().y());
                        tick.lineTo(mark.left() + mark.width() * 0.4, mark.bottom());
                        tick.lineTo(mark.right(), mark.top());
                        painter.setBrush(Qt::NoBrush);
                        painter.drawPath(tick);
                    }
                    painter.setRenderHint(QPainter::Antialiasing, false);
                }
                lastDrawn_.push_back(Drawn{field.id, static_cast<int>(ref.widget), on ? widget.state : QStringLiteral("Off")});
                continue;
            }
            const QString text = password ? bullets(passwordText(field.id)) : pends ? pending->second : valueText(field);
            // The field's size, scaled as the page is: `/DA`'s, else (auto) seven tenths of the widget's height.
            const double heightPt = std::max(1.0, widget.rect.size.height);
            const double scale = rect->height() / heightPt;
            const double points = daSize(widget.look.da.isEmpty() ? field.da : widget.look.da).value_or(heightPt * 0.7);
            QFont font(QStringLiteral("Arial"));
            font.setPixelSize(std::max(4, static_cast<int>(std::lround(points * scale))));
            painter.setFont(font);
            painter.setPen(Qt::black);
            Qt::Alignment align = (field.flags & core::FieldFlag::Multiline) != 0 ? Qt::AlignTop : Qt::AlignVCenter;
            align |= field.quadding == 1 ? Qt::AlignHCenter : field.quadding == 2 ? Qt::AlignRight : Qt::AlignLeft;
            const QRectF inner = rect->adjusted(2.0 * scale, 1.0, -2.0 * scale, -1.0);
            painter.drawText(inner, static_cast<int>(align) | Qt::TextWordWrap, text);
            lastDrawn_.push_back(Drawn{field.id, static_cast<int>(ref.widget), text});
        }
    }

    // 3. THE FOCUS RECTANGLE (D9-10).
    if (display_.focusRect && focused_) {
        if (const std::optional<QRectF> rect = widgetRect(view, *focused_)) {
            const int page = focusedPage();
            const bool onScreen = std::any_of(pagesShown.begin(), pagesShown.end(),
                                              [page](const core::render::PageSlot& s) { return s.pageIndex == page; });
            if (onScreen) {
                QPen pen(Qt::black, 1.0, Qt::DotLine);
                painter.setPen(pen);
                painter.setBrush(Qt::NoBrush);
                painter.drawRect(rect->adjusted(-2.0, -2.0, 2.0, 2.0));
                lastFocusRect_ = true;
            }
        }
    }
    painter.restore();
}

// =====================================================================================================================
// FormFieldEditor
// =====================================================================================================================

FormFieldEditor::FormFieldEditor(Kind kind, QWidget* parent) : QWidget(parent), kind_(kind)
{
    setObjectName(QStringLiteral("formFieldEditor"));
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
}

FormFieldEditor::~FormFieldEditor() = default;

FormFieldEditor* FormFieldEditor::create(const FormField& field, const QString& initial, const QStringList& suggestions,
                                         QWidget* parent)
{
    FormFieldEditor* holder = nullptr;
    switch (field.type) {
    case FieldType::Text:
        if ((field.flags & core::FieldFlag::Multiline) != 0 && !field.isPassword()) {
            holder = new FormFieldEditor(Kind::Lines, parent);
            auto* edit = new QPlainTextEdit(holder);
            edit->setObjectName(QStringLiteral("formFieldLines"));
            edit->setTabChangesFocus(true);
            edit->setFrameShape(QFrame::NoFrame);
            edit->setPlainText(initial);
            holder->editor_ = edit;
            holder->initialText_ = initial;
        } else {
            holder = new FormFieldEditor(Kind::Line, parent);
            auto* edit = new QLineEdit(holder);
            edit->setObjectName(QStringLiteral("formFieldLine"));
            edit->setFrame(false);
            if (field.isPassword()) {
                edit->setEchoMode(QLineEdit::Password);
                holder->password_ = true;
            }
            if (field.maxLen && *field.maxLen > 0) edit->setMaxLength(*field.maxLen);
            edit->setText(initial);
            if (field.quadding == 1) edit->setAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
            else if (field.quadding == 2) edit->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            // D9-11: what this person typed before, offered by prefix -- never into a password (the list is empty).
            if (!suggestions.isEmpty() && !field.isPassword()) {
                auto* completer = new QCompleter(suggestions, edit);
                completer->setCaseSensitivity(Qt::CaseInsensitive);
                completer->setCompletionMode(QCompleter::PopupCompletion);
                completer->setModelSorting(QCompleter::UnsortedModel);
                edit->setCompleter(completer);
            }
            holder->editor_ = edit;
            holder->initialText_ = initial;
        }
        break;
    case FieldType::ComboBox: {
        holder = new FormFieldEditor(Kind::Combo, parent);
        auto* combo = new QComboBox(holder);
        combo->setObjectName(QStringLiteral("formFieldCombo"));
        combo->setFrame(false);
        const bool editable = (field.flags & core::FieldFlag::Edit) != 0;
        combo->setEditable(editable);
        if (editable) combo->setInsertPolicy(QComboBox::NoInsert);
        for (const core::FieldOption& option : field.options)
            combo->addItem(option.display.isEmpty() ? option.exportValue : option.display, option.exportValue);
        const int at = combo->findText(initial);
        if (at >= 0) combo->setCurrentIndex(at);
        else if (editable) combo->setEditText(initial);
        else combo->setCurrentIndex(-1);
        holder->editor_ = combo;
        holder->initialText_ = holder->text();
        if ((field.flags & core::FieldFlag::CommitOnSelChange) != 0) {
            connect(combo, &QComboBox::activated, holder, [holder](int) { emit holder->selectionCommitted(); });
        }
        if (editable && combo->lineEdit() != nullptr) holder->watch(combo->lineEdit());
        holder->watch(combo->view());
        break;
    }
    case FieldType::ListBox: {
        holder = new FormFieldEditor(Kind::List, parent);
        auto* list = new QListWidget(holder);
        list->setObjectName(QStringLiteral("formFieldList"));
        list->setFrameShape(QFrame::NoFrame);
        const bool multi = (field.flags & core::FieldFlag::MultiSelect) != 0;
        list->setSelectionMode(multi ? QAbstractItemView::MultiSelection : QAbstractItemView::SingleSelection);
        for (const core::FieldOption& option : field.options)
            list->addItem(option.display.isEmpty() ? option.exportValue : option.display);
        for (const int index : field.selected) {
            if (QListWidgetItem* item = list->item(index)) item->setSelected(true);
        }
        if (!field.selected.empty()) list->setCurrentRow(field.selected.front(), QItemSelectionModel::NoUpdate);
        holder->editor_ = list;
        holder->initialChoices_ = holder->choices();
        if ((field.flags & core::FieldFlag::CommitOnSelChange) != 0) {
            connect(list, &QListWidget::itemSelectionChanged, holder, [holder] { emit holder->selectionCommitted(); });
        }
        break;
    }
    default:
        return nullptr;
    }
    holder->layout()->addWidget(holder->editor_);
    holder->setFocusProxy(holder->editor_);
    holder->watch(holder->editor_);
    return holder;
}

void FormFieldEditor::watch(QWidget* widget)
{
    if (widget != nullptr) widget->installEventFilter(this);
}

QString FormFieldEditor::text() const
{
    switch (kind_) {
    case Kind::Line: return static_cast<QLineEdit*>(editor_)->text();
    case Kind::Lines: return static_cast<QPlainTextEdit*>(editor_)->toPlainText();
    case Kind::Combo: return static_cast<QComboBox*>(editor_)->currentText();
    case Kind::List: break;
    }
    return QString();
}

std::vector<int> FormFieldEditor::choices() const
{
    std::vector<int> out;
    if (kind_ != Kind::List) return out;
    const auto* list = static_cast<QListWidget*>(editor_);
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->isSelected()) out.push_back(i);
    return out;
}

bool FormFieldEditor::isChanged() const
{
    return kind_ == Kind::List ? choices() != initialChoices_ : text() != initialText_;
}

void FormFieldEditor::reset()
{
    reset(initialText_, initialChoices_);
}

void FormFieldEditor::reset(const QString& text, const std::vector<int>& chosen)
{
    switch (kind_) {
    case Kind::Line: static_cast<QLineEdit*>(editor_)->setText(text); break;
    case Kind::Lines: static_cast<QPlainTextEdit*>(editor_)->setPlainText(text); break;
    case Kind::Combo: {
        auto* combo = static_cast<QComboBox*>(editor_);
        const QSignalBlocker quiet(combo);
        const int at = combo->findText(text);
        if (at >= 0) combo->setCurrentIndex(at);
        else if (combo->isEditable()) combo->setEditText(text);
        else combo->setCurrentIndex(-1);
        break;
    }
    case Kind::List: {
        auto* list = static_cast<QListWidget*>(editor_);
        const QSignalBlocker quiet(list);
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setSelected(std::find(chosen.begin(), chosen.end(), i) != chosen.end());
        break;
    }
    }
    initialText_ = kind_ == Kind::List ? QString() : this->text();
    initialChoices_ = kind_ == Kind::List ? choices() : std::vector<int>{};
}

void FormFieldEditor::beginEdit()
{
    switch (kind_) {
    case Kind::Line: {
        auto* edit = static_cast<QLineEdit*>(editor_);
        edit->deselect();
        edit->end(false);
        break;
    }
    case Kind::Lines: {
        auto* edit = static_cast<QPlainTextEdit*>(editor_);
        edit->moveCursor(QTextCursor::End);
        break;
    }
    case Kind::Combo: static_cast<QComboBox*>(editor_)->showPopup(); break;
    case Kind::List: break;
    }
    editor_->setFocus(Qt::OtherFocusReason);
}

bool FormFieldEditor::insertNewLine()
{
    if (kind_ != Kind::Lines) return false;
    static_cast<QPlainTextEdit*>(editor_)->insertPlainText(QStringLiteral("\n"));
    return true;
}

bool FormFieldEditor::pressSpace()
{
    if (kind_ == Kind::Combo) {
        static_cast<QComboBox*>(editor_)->showPopup();
        return true;
    }
    if (kind_ == Kind::List) {
        auto* list = static_cast<QListWidget*>(editor_);
        QListWidgetItem* item = list->currentItem();
        if (item == nullptr) item = list->item(0);
        if (item == nullptr) return false;
        item->setSelected(!item->isSelected());
        return true;
    }
    return false;
}

void FormFieldEditor::takeFocus(bool selectAll)
{
    editor_->setFocus(Qt::TabFocusReason);
    if (!selectAll) return;
    if (kind_ == Kind::Line) static_cast<QLineEdit*>(editor_)->selectAll();
    else if (kind_ == Kind::Lines) static_cast<QPlainTextEdit*>(editor_)->selectAll();
    else if (kind_ == Kind::Combo) {
        if (QLineEdit* line = static_cast<QComboBox*>(editor_)->lineEdit()) line->selectAll();
    }
}

void FormFieldEditor::place(const QRect& rect, double fontPixels)
{
    // A list box needs room for more than a sliver of a row; a line never less than a line.
    setGeometry(rect);
    QFont font(QStringLiteral("Arial"));
    font.setPixelSize(std::max(6, static_cast<int>(std::lround(fontPixels))));
    editor_->setFont(font);
}

QStringList FormFieldEditor::completions() const
{
    if (kind_ != Kind::Line) return {};
    const QCompleter* completer = static_cast<QLineEdit*>(editor_)->completer();
    if (completer == nullptr) return {};
    QStringList out;
    if (const auto* model = qobject_cast<const QStringListModel*>(completer->model())) out = model->stringList();
    return out;
}

namespace {

// S9 T8: a keystroke offered to the window BEFORE the line takes it. Qt hands a validator the whole text the edit would
// make; what both texts share at each end is kept, so the rest is Acrobat's `event.change` and the part of the old
// text it replaced is `selStart` … `selEnd`. A typed character, a deletion, a paste and an undo inside the line are
// each one keystroke. `setText` -- a reset, an undo of the document -- is never validated, so it is never filtered.
// THE TEXT BEFORE IS KEPT HERE (`last_`, followed through `textChanged`), never read from the line: Qt has already
// put the edit into the line when it asks its validator, so `text()` there is the text AFTER -- every keystroke read
// as no change at all (found by A-61's own case at T8).
class KeystrokeValidator final : public QValidator {
public:
    KeystrokeValidator(QLineEdit* line, const FormFieldEditor::Filter* filter)
        : QValidator(line), line_(line), filter_(filter), last_(line->text())
    {
        connect(line, &QLineEdit::textChanged, this, [this](const QString& text) { last_ = text; });
    }

    State validate(QString& input, int& pos) const override
    {
        if (line_ == nullptr || filter_ == nullptr || !*filter_) return Acceptable;
        const QString before = last_;
        if (input == before) return Acceptable;
        const qsizetype most = std::min(before.size(), input.size());
        qsizetype prefix = 0;
        while (prefix < most && before[prefix] == input[prefix]) ++prefix;
        qsizetype suffix = 0;
        while (suffix < most - prefix && before[before.size() - 1 - suffix] == input[input.size() - 1 - suffix]) ++suffix;
        FormOverlay::Keystroke keystroke;
        keystroke.value = before;
        keystroke.change = input.mid(prefix, input.size() - prefix - suffix);
        keystroke.selStart = static_cast<int>(prefix);
        keystroke.selEnd = static_cast<int>(before.size() - suffix);
        // What the line will hold if this keystroke is taken: a late refusal puts the text back only if it still does.
        auto made = std::make_shared<QString>(input);
        QPointer<QLineEdit> line(line_);
        FormOverlay::Later later = [line, made](const QString& text) {
            if (line && line->text() == *made) line->setText(text);
        };
        const FormOverlay::KeystrokeVerdict verdict = (*filter_)(keystroke, std::move(later));
        if (!verdict.accepted) return Invalid;
        if (verdict.change != keystroke.change) {
            input = before.left(keystroke.selStart) + verdict.change + before.mid(keystroke.selEnd);
            pos = keystroke.selStart + static_cast<int>(verdict.change.size());
            *made = input;
        }
        return Acceptable;
    }

private:
    QLineEdit* line_;
    const FormFieldEditor::Filter* filter_;
    QString last_;   // what the line held before the edit being validated
};

} // namespace

void FormFieldEditor::setKeystrokeFilter(Filter filter)
{
    filter_ = std::move(filter);
    QLineEdit* line = nullptr;
    if (kind_ == Kind::Line && !password_) line = static_cast<QLineEdit*>(editor_);
    else if (kind_ == Kind::Combo) line = static_cast<QComboBox*>(editor_)->lineEdit();   // null unless editable
    if (line != nullptr) line->setValidator(new KeystrokeValidator(line, &filter_));
}

bool FormFieldEditor::popupOpen() const
{
    if (kind_ == Kind::Combo) {
        const QAbstractItemView* view = static_cast<QComboBox*>(editor_)->view();
        return view != nullptr && view->isVisible();
    }
    if (kind_ == Kind::Line) {
        const QCompleter* completer = static_cast<QLineEdit*>(editor_)->completer();
        return completer != nullptr && completer->popup() != nullptr && completer->popup()->isVisible();
    }
    return false;
}

bool FormFieldEditor::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        auto* key = static_cast<QKeyEvent*>(event);
        const int code = key->key();
        const bool commitKeys = isEnterKey(code) || code == Qt::Key_Escape || code == Qt::Key_F2;
        if (popupOpen()) {
            // AN OPEN LIST OWNS ITS KEYS: `Enter` chooses, `Esc` closes, the arrows move, `Space` too in a combo's.
            if (commitKeys || code == Qt::Key_Up || code == Qt::Key_Down || code == Qt::Key_Space) {
                event->accept();
                return true;
            }
            return QWidget::eventFilter(watched, event);
        }
        // THE FORM'S KEYS GO TO `ShortcutBinder`, NOT TO THE EDITOR (header): declined, so the chord resolves --
        // `Enter` commits, `Esc` reverts, `F2` begins editing, `Ctrl+Enter` breaks a line.
        if (commitKeys) {
            event->ignore();
            return true;
        }
        return QWidget::eventFilter(watched, event);
    }
    if (event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        const bool plain = (key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) == 0;
        if (plain && !popupOpen() && (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab)) {
            const bool forward = key->key() == Qt::Key_Tab && (key->modifiers() & Qt::ShiftModifier) == 0;
            emit tabbed(forward);
            key->accept();
            return true;
        }
    }
    if (event->type() == QEvent::FocusOut) {
        const auto* focus = static_cast<QFocusEvent*>(event);
        if (focus->reason() != Qt::PopupFocusReason) {
            // Asked once the focus has settled: a pop-up of the editor's own, or the editor's own child, is not leaving.
            QPointer<FormFieldEditor> self(this);
            QTimer::singleShot(0, this, [self] {
                if (!self || !self->isVisible()) return;
                QWidget* now = QApplication::focusWidget();
                if (now != nullptr && (self->isAncestorOf(now) || now == self.data())) return;
                if (self->popupOpen()) return;
                if (now != nullptr && self->kind_ == Kind::Combo) {
                    const QAbstractItemView* view = static_cast<QComboBox*>(self->editor_)->view();
                    if (view != nullptr && (view == now || view->isAncestorOf(now))) return;
                }
                emit self->left();
            });
        }
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace rawpage::ui
