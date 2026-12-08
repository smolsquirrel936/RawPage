// core/cmd/commands/MetadataCommands -- `EditMetadataCommand`, one of the two commands Stage 8 adds (D8-1). Stage 8
// T5, decision D8-8 (`Stage8-SaveExport-Plan.md` §3.3).
//
// THE SHAPE IS THE TAG COMMANDS' (`StructureCommands.h`): `apply()` computes the metadata after it from the model's
// (`applied`), hands it WHOLE to `MutationSink::setMetadata` -- which may refuse, by key -- and only then changes the
// model; `revert()` hands the metadata before. The command carries only its intent -- the fields it sets, the custom
// keys whole when they changed, the packet whole when a person typed it -- so a replay computes the same metadata from
// the same document (D7-24). It draws nothing on any page: the scope is `Scope::nothing()`.
//
// WHAT AN EDIT WRITES (D8-8): each field into the Info dictionary AND into the packet, so the two agree afterwards --
// the packet by span (`core/doc/XmpPacket`), every byte of a schema nobody here knows kept. A malformed packet is not
// touched: the Info half is written and the packet stays as it was. A document with no packet gets none, and a packet
// typed as text is refused for one that has none (`error.metadata.noPacket`) -- creating a packet is not something
// this command does. A packet typed as text is accepted only when it parses (`error.metadata.packetInvalid`, its
// reason as context); the fields of the same edit are then written over it. No edit sets a date: a SAVE writes the
// modification date (D8-9), and the creation date and the producer are never edited.

#ifndef RAWPAGE_CORE_CMD_COMMANDS_METADATACOMMANDS_H
#define RAWPAGE_CORE_CMD_COMMANDS_METADATACOMMANDS_H

#include "core/cmd/Command.h"
#include "core/doc/Metadata.h"
#include "core/doc/Scope.h"

#include <QByteArray>
#include <QJsonObject>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace rawpage::core {

// What one edit changes -- only what it names.
struct MetadataEdit {
    // Title, Author, Subject, Keywords, Creator: the value each half is to hold. Created, Modified and Producer are
    // refused (`error.metadata.fieldNotEditable`): the dates are a save's, the producer a copy's (D8-9).
    std::vector<std::pair<Metadata::Field, QString>> fields;
    // The custom Info keys, WHOLE, in order: one left out is removed.
    std::optional<std::vector<InfoEntry>> custom;
    // The packet, WHOLE, as a person typed it.
    std::optional<QByteArray> packet;

    bool isEmpty() const noexcept { return fields.empty() && !custom && !packet; }
};

class EditMetadataCommand final : public Command {
public:
    static constexpr QLatin1String kTypeId{"metadata.edit"};
    // At most this many custom keys, each key and value at most `kMaxText` characters.
    static constexpr int kMaxCustom = 256;
    static constexpr int kMaxText = 65536;

    explicit EditMetadataCommand(MetadataEdit edit);
    const MetadataEdit& edit() const noexcept { return edit_; }

    // The metadata `from` becomes under `edit`, or why not, by key -- with nothing changed.
    static Result<Metadata> applied(const Metadata& from, const MetadataEdit& edit);

    QLatin1String typeId() const override { return kTypeId; }
    CatalogText name() const override;   // command.metadata.edit
    // {"type", "fields": {"title": ...}, "custom": [{"key", "value"}], "packet": base64}
    QJsonObject serialize() const override;
    static Result<std::unique_ptr<Command>> deserialize(const QJsonObject& json);

    Scope scope() const override { return Scope::nothing(); }
    Operation operation() const override { return Operation::EditMetadata; }
    Status permitted(const Document& document) const override;
    std::optional<Error> refusal() const override { return refusal_; }
    bool apply(Document& document, MutationSink& sink) override;
    bool revert(Document& document, MutationSink& sink) override;

private:
    MetadataEdit edit_;
    std::optional<Metadata> before_;
    std::optional<Error> refusal_;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_CMD_COMMANDS_METADATACOMMANDS_H
