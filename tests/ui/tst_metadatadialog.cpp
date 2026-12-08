// tests/ui/tst_metadatadialog.cpp -- Document Properties edits: one command for one OK, none when nothing changed, a packet
// that does not parse refused in place, a disagreement shown with neither half chosen, a read-only document saying why;
// the shell handing it the model and registering Revert is `tst_properties.cpp`'s. Stage 8 T5, decisions D8-8 and D8-10; guide case A-37 and
// A-38's registration half (`Stage8-SaveExport-Testing-Guide.md` §5.7).
//
// WHAT IT DOES NOT COVER (convention 19). The dialog is never `exec()`d -- offscreen a modal is shown to nobody (Stage 1's
// I-23) -- so *OK* is `tryAccept()`, which the button's signal calls; that the button reaches it is the connection's claim.
// What the command then writes is `tests/unit/tst_metadataedit.cpp`'s, through the shipped sink. Revert itself -- the
// file loaded again, every page against a fresh open -- is `tests/composition/tst_metadataproduct.cpp`'s, with the engine.

#include <catch2/catch_test_macros.hpp>

#include "core/cmd/ActionRegistry.h"
#include "core/cmd/CommandJournal.h"
#include "core/cmd/commands/MetadataCommands.h"
#include "core/doc/Document.h"
#include "ui/dialogs/DocumentPropertiesDialog.h"
#include "ui/shell/DocumentWindow.h"
#include "ui/shell/MainWindow.h"

#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTableWidget>

#include <memory>

using namespace rawpage;
using core::ActionId;
using ui::DocumentPropertiesDialog;
using Field = DocumentPropertiesDialog::Field;

namespace {

QByteArray packetSaying(const QString& title, const QString& author)
{
    return QStringLiteral(
               "<?xpacket begin=\"﻿\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
               "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
               "  <rdf:Description rdf:about=\"\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\">\n"
               "   <dc:title><rdf:Alt><rdf:li xml:lang=\"x-default\">%1</rdf:li></rdf:Alt></dc:title>\n"
               "   <dc:creator><rdf:Seq><rdf:li>%2</rdf:li></rdf:Seq></dc:creator>\n"
               "  </rdf:Description>\n </rdf:RDF>\n</x:xmpmeta>\n<?xpacket end=\"w\"?>")
        .arg(title, author)
        .toUtf8();
}

DocumentPropertiesDialog::Properties editable()
{
    DocumentPropertiesDialog::Properties properties;
    properties.editable = true;
    properties.pageCount = 1;
    properties.info.hasInfo = true;
    properties.info.title = QStringLiteral("Title");
    properties.info.author = QStringLiteral("Ana");
    properties.info.keywords = QStringLiteral("a, b");
    properties.info.custom = {{QStringLiteral("Department"), QStringLiteral("Records")}};
    properties.info.xmp = core::XmpPacket::parse(packetSaying(QStringLiteral("Title"), QStringLiteral("Ana")));
    REQUIRE(properties.info.xmp.isParsed());
    return properties;
}

const core::MetadataEdit& editOf(const std::unique_ptr<core::Command>& command)
{
    const auto* edit = dynamic_cast<const core::EditMetadataCommand*>(command.get());
    REQUIRE(edit != nullptr);
    return edit->edit();
}

} // namespace

TEST_CASE("properties.edit one OK makes one command naming only what changed, and none when nothing did", "[properties][metadata][A-37]")
{
    SECTION("nothing changed: accepted, no command")
    {
        DocumentPropertiesDialog dialog(editable());
        REQUIRE(dialog.editor(Field::Title) != nullptr);
        CHECK(dialog.value(Field::Title) == QStringLiteral("Title"));
        CHECK(dialog.tryAccept());
        CHECK(dialog.result() == QDialog::Accepted);
        CHECK(dialog.takeCommand() == nullptr);
    }
    SECTION("the title and the keywords: those two, nothing else")
    {
        DocumentPropertiesDialog dialog(editable());
        dialog.editor(Field::Title)->setText(QStringLiteral("New title"));
        dialog.editor(Field::Keywords)->setText(QString());
        REQUIRE(dialog.tryAccept());
        const std::unique_ptr<core::Command> command = dialog.takeCommand();
        REQUIRE(command != nullptr);
        CHECK(command->typeId() == core::EditMetadataCommand::kTypeId);
        const core::MetadataEdit& edit = editOf(command);
        REQUIRE(edit.fields.size() == 2);
        CHECK(edit.fields[0] == std::make_pair(core::Metadata::Field::Title, QStringLiteral("New title")));
        CHECK(edit.fields[1] == std::make_pair(core::Metadata::Field::Keywords, QString()));
        CHECK_FALSE(edit.custom.has_value());
        CHECK_FALSE(edit.packet.has_value());
        CHECK(dialog.takeCommand() == nullptr);   // taken once
    }
    SECTION("custom keys: one changed, one added, the table whole")
    {
        DocumentPropertiesDialog dialog(editable());
        QTableWidget* table = dialog.customKeys();
        REQUIRE(table != nullptr);
        REQUIRE(table->rowCount() == 1);
        table->item(0, 1)->setText(QStringLiteral("Archive"));
        table->insertRow(1);
        table->setItem(1, 0, new QTableWidgetItem(QStringLiteral("Case number")));
        table->setItem(1, 1, new QTableWidgetItem(QStringLiteral("17")));
        table->insertRow(2);   // a row added and left blank is not a key
        REQUIRE(dialog.tryAccept());
        const std::unique_ptr<core::Command> command = dialog.takeCommand();
        REQUIRE(command != nullptr);
        const core::MetadataEdit& edit = editOf(command);
        CHECK(edit.fields.empty());
        REQUIRE(edit.custom.has_value());
        CHECK(*edit.custom == std::vector<core::InfoEntry>{{QStringLiteral("Department"), QStringLiteral("Archive")},
                                                           {QStringLiteral("Case number"), QStringLiteral("17")}});
    }
    SECTION("the packet as text")
    {
        DocumentPropertiesDialog dialog(editable());
        REQUIRE(dialog.packetText() != nullptr);
        CHECK_FALSE(dialog.packetText()->isReadOnly());
        dialog.packetText()->setPlainText(QString::fromUtf8(packetSaying(QStringLiteral("Typed"), QStringLiteral("Ana"))));
        REQUIRE(dialog.tryAccept());
        const std::unique_ptr<core::Command> command = dialog.takeCommand();
        REQUIRE(command != nullptr);
        REQUIRE(editOf(command).packet.has_value());
        CHECK(core::XmpPacket::parse(*editOf(command).packet).value(core::XmpField::Title) == QStringLiteral("Typed"));
    }
}

TEST_CASE("properties.edit a packet that does not parse, or a key the command refuses, is refused in place", "[properties][metadata][A-37]")
{
    SECTION("the packet")
    {
        DocumentPropertiesDialog dialog(editable());
        dialog.packetText()->setPlainText(QStringLiteral("<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><rdf:RDF"));
        CHECK_FALSE(dialog.tryAccept());
        CHECK(dialog.result() != QDialog::Accepted);
        CHECK(dialog.takeCommand() == nullptr);
        REQUIRE(dialog.packetNote() != nullptr);
        CHECK_FALSE(dialog.packetNote()->isHidden());
        CHECK_FALSE(dialog.packetNote()->text().isEmpty());
        // Corrected, it goes through.
        dialog.packetText()->setPlainText(QString::fromUtf8(packetSaying(QStringLiteral("Fixed"), QStringLiteral("Ana"))));
        CHECK(dialog.tryAccept());
        CHECK(dialog.takeCommand() != nullptr);
    }
    SECTION("a custom key named like a standard one")
    {
        DocumentPropertiesDialog dialog(editable());
        dialog.customKeys()->item(0, 0)->setText(QStringLiteral("Title"));
        CHECK_FALSE(dialog.tryAccept());
        CHECK(dialog.takeCommand() == nullptr);
        CHECK_FALSE(dialog.notice()->isHidden());
        CHECK(dialog.notice()->text().contains(QStringLiteral("Title")));
    }
}

TEST_CASE("properties.edit a disagreement shows both halves and the field starts empty", "[properties][metadata][A-37][A-32]")
{
    DocumentPropertiesDialog::Properties properties = editable();
    properties.info.xmp = core::XmpPacket::parse(packetSaying(QStringLiteral("XMP title"), QStringLiteral("Ana")));
    REQUIRE(properties.info.disagrees(core::Metadata::Field::Title));
    DocumentPropertiesDialog dialog(properties);
    QLabel* note = dialog.disagreement(Field::Title);
    REQUIRE(note != nullptr);
    CHECK(note->text().contains(QStringLiteral("Title")));
    CHECK(note->text().contains(QStringLiteral("XMP title")));
    CHECK(dialog.disagreement(Field::Author) == nullptr);   // they agree
    // Neither chosen: empty, and left empty it changes nothing.
    CHECK(dialog.editor(Field::Title)->text().isEmpty());
    CHECK_FALSE(dialog.editor(Field::Title)->placeholderText().isEmpty());
    REQUIRE(dialog.tryAccept());
    CHECK(dialog.takeCommand() == nullptr);
}

TEST_CASE("properties.edit a document that may not be edited shows labels and says why", "[properties][metadata][A-37]")
{
    DocumentPropertiesDialog::Properties properties = editable();
    properties.editable = false;
    properties.readOnlyReason = QStringLiteral("the document is encrypted");
    DocumentPropertiesDialog dialog(properties);
    CHECK(dialog.findChildren<QLineEdit*>().isEmpty());
    CHECK(dialog.valueLabel(Field::Title) != nullptr);
    CHECK(dialog.packetText()->isReadOnly());
    CHECK(dialog.customKeys()->editTriggers() == QAbstractItemView::NoEditTriggers);
    CHECK_FALSE(dialog.notice()->isHidden());
    CHECK(dialog.notice()->text().contains(QStringLiteral("the document is encrypted")));
    CHECK(dialog.tryAccept());
    CHECK(dialog.takeCommand() == nullptr);

    SECTION("a malformed packet is shown read-only, saying why, in an editable dialog")
    {
        DocumentPropertiesDialog::Properties broken = editable();
        broken.info.xmp = core::XmpPacket::parse(QByteArray("<x:xmpmeta><unclosed>"));
        REQUIRE_FALSE(broken.info.xmp.isParsed());
        DocumentPropertiesDialog malformed(broken);
        CHECK(malformed.packetText()->isReadOnly());
        CHECK_FALSE(malformed.packetNote()->text().isEmpty());
        CHECK(malformed.editor(Field::Title) != nullptr);   // the Info half is still edited
    }
    SECTION("no packet: none to type into")
    {
        DocumentPropertiesDialog::Properties none = editable();
        none.info.xmp = core::XmpPacket();
        DocumentPropertiesDialog absent(none);
        CHECK_FALSE(absent.packetText()->isEnabled());
        CHECK_FALSE(absent.packetNote()->text().isEmpty());
    }
}
