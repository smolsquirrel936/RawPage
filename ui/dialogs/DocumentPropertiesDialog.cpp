#include "ui/dialogs/DocumentPropertiesDialog.h"
#include "ui/dialogs/PlainRows.h"

#include "core/cmd/commands/MetadataCommands.h"
#include "ui/shell/Catalog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStringDecoder>
#include <QStringEncoder>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <set>

namespace rawpage::ui {
namespace {

using MField = core::Metadata::Field;

// The em dash an absent field shows. A CATALOG ENTRY rather than a literal, for the reason
// `StatusBar` records for the same character: CJK typography sets a dash differently, and "it is
// only punctuation" is how a Latin em dash ends up in the middle of a Chinese dialog.
QString absent()
{
    return catalog::translate(catalog::key::PropertiesAbsent);
}

QString orAbsent(const QString& text)
{
    return text.isEmpty() ? absent() : text;
}

// A stored PDF date, formatted where it parses and shown VERBATIM where it does not (guide case
// A-28's rule, at the surface it was written for). A date the product invented would be a fact
// about the document that the document does not contain.
QString formatDate(const QString& stored)
{
    if (stored.isEmpty()) return absent();
    const std::optional<QDateTime> parsed = core::Metadata::parseDate(stored);
    if (!parsed.has_value()) return stored;
    return QLocale().toString(*parsed, QLocale::ShortFormat);
}

QString formatXmpDate(const QString& stored)
{
    const std::optional<QDateTime> parsed = core::Metadata::parseXmpDate(stored);
    return parsed ? QLocale().toString(*parsed, QLocale::ShortFormat) : stored;
}

QStringConverter::Encoding converterOf(core::XmpPacket::Encoding encoding)
{
    switch (encoding) {
    case core::XmpPacket::Encoding::Utf16BE: return QStringConverter::Utf16BE;
    case core::XmpPacket::Encoding::Utf16LE: return QStringConverter::Utf16LE;
    case core::XmpPacket::Encoding::Utf8: break;
    }
    return QStringConverter::Utf8;
}

QString packetAsText(const core::XmpPacket& packet)
{
    QStringDecoder decoder(converterOf(packet.encoding()), QStringConverter::Flag::ConvertInitialBom);
    return decoder.decode(packet.bytes());
}

QByteArray textAsPacket(const QString& text, core::XmpPacket::Encoding encoding)
{
    QStringEncoder encoder(converterOf(encoding), QStringConverter::Flag::Default);
    return encoder.encode(text);
}

} // namespace

DocumentPropertiesDialog::DocumentPropertiesDialog(const Properties& properties, QWidget* parent)
    : QDialog(parent), properties_(properties)
{
    setObjectName(QStringLiteral("documentPropertiesDialog"));
    setWindowTitle(catalog::translate(catalog::key::PropertiesTitle));

    auto* layout = new QVBoxLayout(this);
    notice_ = new QLabel(this);
    notice_->setObjectName(QStringLiteral("documentPropertiesNotice"));
    notice_->setWordWrap(true);
    notice_->setVisible(false);
    if (!properties_.editable && !properties_.readOnlyReason.isEmpty()) {
        notice_->setText(catalog::translate(catalog::key::PropertiesReadOnly).arg(properties_.readOnlyReason));
        notice_->setVisible(true);
    }
    layout->addWidget(notice_);

    auto* tabs = new QTabWidget(this);
    tabs->setObjectName(QStringLiteral("documentPropertiesTabs"));
    layout->addWidget(tabs);
    auto* description = new QWidget(tabs);
    auto* form = new QFormLayout(description);
    tabs->addTab(description, catalog::translate(catalog::key::PropertiesTabDescription));

    const core::Metadata& info = properties_.info;
    const auto textRow = [&](Field field, QLatin1String key, MField metadataField) {
        if (properties_.editable) addEditableRow(form, field, key, metadataField);
        else addRow(form, field, key, orAbsent(info.info(metadataField)));
        addDisagreement(form, field, metadataField);
    };
    textRow(Field::Title, catalog::key::PropertiesFieldTitle, MField::Title);
    textRow(Field::Author, catalog::key::PropertiesFieldAuthor, MField::Author);
    textRow(Field::Subject, catalog::key::PropertiesFieldSubject, MField::Subject);
    textRow(Field::Keywords, catalog::key::PropertiesFieldKeywords, MField::Keywords);
    addRow(form, Field::Creator, catalog::key::PropertiesFieldCreator, orAbsent(info.creator));
    addDisagreement(form, Field::Creator, MField::Creator);
    addRow(form, Field::Producer, catalog::key::PropertiesFieldProducer, orAbsent(info.producer));
    addDisagreement(form, Field::Producer, MField::Producer);
    addRow(form, Field::Created, catalog::key::PropertiesFieldCreated, formatDate(info.creationDate));
    addDisagreement(form, Field::Created, MField::Created);
    addRow(form, Field::Modified, catalog::key::PropertiesFieldModified, formatDate(info.modificationDate));
    addDisagreement(form, Field::Modified, MField::Modified);

    addRow(form, Field::Version, catalog::key::PropertiesFieldVersion, orAbsent(info.pdfVersion));
    addRow(form, Field::Pages, catalog::key::PropertiesFieldPages,
           properties_.pageCount > 0 ? QString::number(properties_.pageCount) : absent());

    // THE CURRENT PAGE'S SIZE, not the document's: a PDF may carry a different size on every page,
    // and `corpus/ordinary/mixed-page-sizes.pdf` exists because it does. Which page it is, is said
    // on the row rather than assumed -- by its LABEL where the document has one, because a
    // document with roman front matter has two page 1s and the reader is looking at one of them.
    if (properties_.pageCount > 0 && properties_.currentPageSize.width > 0.0) {
        const QString page = properties_.currentPageLabel.isEmpty()
                                 ? QString::number(properties_.currentPage + 1)
                                 : properties_.currentPageLabel;
        addRow(form, Field::PageSize, catalog::key::PropertiesFieldPageSize,
               catalog::translate(catalog::key::PropertiesPageSizeValue)
                   .arg(QString::number(properties_.currentPageSize.width, 'f', 1),
                        QString::number(properties_.currentPageSize.height, 'f', 1),
                        QString::number(properties_.currentPageSize.width * 25.4 / 72.0, 'f', 0),
                        QString::number(properties_.currentPageSize.height * 25.4 / 72.0, 'f', 0),
                        page));
    } else {
        addRow(form, Field::PageSize, catalog::key::PropertiesFieldPageSize, absent());
    }

    // **WHAT THIS ROW CLAIMS AND WHAT IT DOES NOT.** It says whether a password was asked for on
    // the way in, which is all the product knows today: the backend does not report encryption
    // separately (`ui/shell/DocumentWindow::isProtected`). It says nothing about WHAT the
    // protection permits -- printing, copying, editing -- because permission ENFORCEMENT is Stage
    // 10's and a dialog that listed permissions nothing enforces would be the product claiming a
    // capability it does not have.
    addRow(form, Field::Security, catalog::key::PropertiesFieldSecurity,
           catalog::translate(properties_.encrypted ? catalog::key::PropertiesSecurityPassword
                                                    : catalog::key::PropertiesSecurityNone));

    addRow(form, Field::Repaired, catalog::key::PropertiesFieldRepaired,
           catalog::translate(properties_.repaired ? catalog::key::PropertiesRepairedYes
                                                   : catalog::key::PropertiesRepairedNo));

    addRow(form, Field::Path, catalog::key::PropertiesFieldPath, orAbsent(properties_.path));
    addRow(form, Field::FileSize, catalog::key::PropertiesFieldSize,
           properties_.fileSize >= 0
               ? QLocale().formattedDataSize(properties_.fileSize, 2, QLocale::DataSizeSIFormat)
               : absent());

    tabs->addTab(buildCustom(), catalog::translate(catalog::key::PropertiesTabCustom));
    tabs->addTab(buildPacket(), catalog::translate(catalog::key::PropertiesTabXmp));

    auto* buttons = new QDialogButtonBox(properties_.editable ? QDialogButtonBox::Ok | QDialogButtonBox::Cancel
                                                              : QDialogButtonBox::Close,
                                         this);
    buttons->setObjectName(QStringLiteral("documentPropertiesButtons"));
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { tryAccept(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

DocumentPropertiesDialog::~DocumentPropertiesDialog() = default;

void DocumentPropertiesDialog::addRow(QFormLayout* form, Field field, QLatin1String labelKey,
                                      const QString& text)
{
    auto* value = new QLabel(text, this);

    // SELECTABLE, NOT EDITABLE. A person reading a support thread has to be able to copy the
    // producer string and the path out of here; a `QLineEdit` would let them copy it too and would
    // also look like a field that ought to accept typing, which is the confusion D4-4 refuses.
    value->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    value->setWordWrap(true);

    form->addRow(catalog::translate(labelKey), value);
    values_[field] = value;
}

void DocumentPropertiesDialog::addEditableRow(QFormLayout* form, Field field, QLatin1String labelKey,
                                              MField metadataField)
{
    auto* edit = new QLineEdit(this);
    edit->setObjectName(QStringLiteral("documentProperties.") + QString::number(static_cast<int>(field)));
    // NEITHER HALF CHOSEN (the header): a field the two halves disagree on starts empty.
    const QString seed = properties_.info.disagrees(metadataField) ? QString() : properties_.info.info(metadataField).isEmpty()
                                                                                    ? properties_.info.fromXmp(metadataField).value_or(QString())
                                                                                    : properties_.info.info(metadataField);
    edit->setText(seed);
    if (properties_.info.disagrees(metadataField))
        edit->setPlaceholderText(catalog::translate(catalog::key::PropertiesDisagreePlaceholder));
    seeds_[field] = seed;
    form->addRow(catalog::translate(labelKey), edit);
    editors_[field] = edit;
}

void DocumentPropertiesDialog::addDisagreement(QFormLayout* form, Field field, MField metadataField)
{
    if (!properties_.info.disagrees(metadataField)) return;
    const QString xmp = properties_.info.fromXmp(metadataField).value_or(QString());
    const bool date = metadataField == MField::Created || metadataField == MField::Modified;
    auto* note = new QLabel(catalog::translate(catalog::key::PropertiesDisagree)
                                .arg(date ? formatDate(properties_.info.info(metadataField)) : properties_.info.info(metadataField),
                                     date ? formatXmpDate(xmp) : xmp),
                            this);
    note->setObjectName(QStringLiteral("documentPropertiesDisagree"));
    note->setWordWrap(true);
    note->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    form->addRow(QString(), note);
    disagreements_[field] = note;
}

QWidget* DocumentPropertiesDialog::buildCustom()
{
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    custom_ = new QTableWidget(static_cast<int>(properties_.info.custom.size()), 2, page);
    custom_->setObjectName(QStringLiteral("documentPropertiesCustom"));
    custom_->setHorizontalHeaderLabels({catalog::translate(catalog::key::PropertiesCustomKey),
                                        catalog::translate(catalog::key::PropertiesCustomValue)});
    custom_->horizontalHeader()->setStretchLastSection(true);
    showPlainRows(*custom_);   // Stage 8 guide I-43
    for (int row = 0; row < static_cast<int>(properties_.info.custom.size()); ++row) {
        const core::InfoEntry& entry = properties_.info.custom[static_cast<std::size_t>(row)];
        custom_->setItem(row, 0, new QTableWidgetItem(entry.key));
        custom_->setItem(row, 1, new QTableWidgetItem(entry.value));
    }
    if (!properties_.editable) custom_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(custom_);
    if (properties_.editable) {
        auto* row = new QHBoxLayout;
        auto* add = new QPushButton(catalog::translate(catalog::key::PropertiesCustomAdd), page);
        add->setObjectName(QStringLiteral("documentPropertiesCustomAdd"));
        auto* remove = new QPushButton(catalog::translate(catalog::key::PropertiesCustomRemove), page);
        remove->setObjectName(QStringLiteral("documentPropertiesCustomRemove"));
        connect(add, &QPushButton::clicked, this, [this] {
            const int at = custom_->rowCount();
            custom_->insertRow(at);
            custom_->setItem(at, 0, new QTableWidgetItem);
            custom_->setItem(at, 1, new QTableWidgetItem);
            custom_->setCurrentCell(at, 0);
            custom_->editItem(custom_->item(at, 0));
        });
        connect(remove, &QPushButton::clicked, this, [this] {
            if (custom_->currentRow() >= 0) custom_->removeRow(custom_->currentRow());
        });
        row->addWidget(add);
        row->addWidget(remove);
        row->addStretch(1);
        layout->addLayout(row);
    }
    return page;
}

QWidget* DocumentPropertiesDialog::buildPacket()
{
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    packetNote_ = new QLabel(page);
    packetNote_->setObjectName(QStringLiteral("documentPropertiesPacketNote"));
    packetNote_->setWordWrap(true);
    packet_ = new QPlainTextEdit(page);
    packet_->setObjectName(QStringLiteral("documentPropertiesPacket"));
    packet_->setLineWrapMode(QPlainTextEdit::NoWrap);
    const core::XmpPacket& xmp = properties_.info.xmp;
    if (xmp.isAbsent()) {
        packetNote_->setText(catalog::translate(catalog::key::PropertiesPacketAbsent));
        packet_->setReadOnly(true);
        packet_->setEnabled(false);
    } else {
        packetSeed_ = xmp.isParsed() ? packetAsText(xmp) : QString::fromUtf8(xmp.bytes());
        packet_->setPlainText(packetSeed_);
        packetSeed_ = packet_->toPlainText();   // as the widget holds it, so an untouched packet compares equal
        if (!xmp.isParsed()) {
            const QString why = xmp.problem() ? catalog::translateError(QString(xmp.problem()->messageKey), xmp.problem()->context)
                                              : QString();
            packetNote_->setText(catalog::translate(catalog::key::PropertiesPacketMalformed).arg(why));
            packet_->setReadOnly(true);
        } else {
            packetNote_->setVisible(false);
            packet_->setReadOnly(!properties_.editable);
        }
    }
    layout->addWidget(packetNote_);
    layout->addWidget(packet_);
    return page;
}

core::MetadataEdit DocumentPropertiesDialog::collect() const
{
    core::MetadataEdit edit;
    const std::pair<Field, MField> fields[] = {
        {Field::Title, MField::Title}, {Field::Author, MField::Author}, {Field::Subject, MField::Subject},
        {Field::Keywords, MField::Keywords}};
    for (const auto& [field, metadataField] : fields) {
        const auto found = editors_.find(field);
        if (found == editors_.end()) continue;
        const QString text = found->second->text();
        if (text != seeds_.at(field)) edit.fields.emplace_back(metadataField, text);
    }
    std::vector<core::InfoEntry> custom;
    for (int row = 0; row < custom_->rowCount(); ++row) {
        const QTableWidgetItem* key = custom_->item(row, 0);
        const QTableWidgetItem* value = custom_->item(row, 1);
        const QString k = key ? key->text().trimmed() : QString();
        const QString v = value ? value->text() : QString();
        if (k.isEmpty() && v.isEmpty()) continue;   // a row added and left blank
        custom.push_back(core::InfoEntry{k, v});
    }
    if (custom != properties_.info.custom) edit.custom = std::move(custom);
    if (properties_.info.xmp.isParsed() && packet_->toPlainText() != packetSeed_)
        edit.packet = textAsPacket(packet_->toPlainText(), properties_.info.xmp.encoding());
    return edit;
}

bool DocumentPropertiesDialog::tryAccept()
{
    if (!properties_.editable) {
        accept();
        return true;
    }
    const core::MetadataEdit edit = collect();
    if (edit.isEmpty()) {
        command_.reset();
        accept();
        return true;
    }
    // Checked as the command will be, so a refusal is said HERE, with the dialog still open.
    const core::Result<core::Metadata> checked = core::EditMetadataCommand::applied(properties_.info, edit);
    if (!checked) {
        const QString why = catalog::translateError(QString(checked.error().messageKey), checked.error().context);
        if (edit.packet && checked.error().messageKey == QLatin1String("error.metadata.packetInvalid")) {
            const QString detail = checked.error().context.isEmpty()
                                       ? why
                                       : catalog::translateError(checked.error().context, QString());
            packetNote_->setText(catalog::translate(catalog::key::PropertiesPacketInvalid).arg(detail));
            packetNote_->setVisible(true);
        } else {
            notice_->setText(catalog::translate(catalog::key::PropertiesRefused).arg(why));
            notice_->setVisible(true);
        }
        return false;
    }
    command_ = std::make_unique<core::EditMetadataCommand>(edit);
    accept();
    return true;
}

std::unique_ptr<core::Command> DocumentPropertiesDialog::takeCommand()
{
    return std::move(command_);
}

QLabel* DocumentPropertiesDialog::valueLabel(Field field) const
{
    const auto found = values_.find(field);
    return found == values_.end() ? nullptr : found->second;
}

QLineEdit* DocumentPropertiesDialog::editor(Field field) const
{
    const auto found = editors_.find(field);
    return found == editors_.end() ? nullptr : found->second;
}

QLabel* DocumentPropertiesDialog::disagreement(Field field) const
{
    const auto found = disagreements_.find(field);
    return found == disagreements_.end() ? nullptr : found->second;
}

QString DocumentPropertiesDialog::value(Field field) const
{
    if (const QLineEdit* edit = editor(field)) return edit->text();
    const QLabel* label = valueLabel(field);
    return label == nullptr ? QString() : label->text();
}

bool DocumentPropertiesDialog::canAsk()
{
    return QGuiApplication::platformName() != QLatin1String("offscreen");
}

} // namespace rawpage::ui
