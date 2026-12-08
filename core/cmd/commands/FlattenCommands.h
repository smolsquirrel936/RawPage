// core/cmd/commands/FlattenCommands -- `FlattenContentCommand`, the second of the two commands Stage 8 adds (D8-1).
// Stage 8 T6, decision D8-11 (`Stage8-SaveExport-Plan.md` §3.3).
//
// WHAT IT DOES. `core/doc/Flatten`'s plan, applied in one step over any page set: every listing it takes out leaves the
// page (`MutationSink::removeAnnotations`, the delete's own path -- each dictionary stays in the file, listed nowhere), and
// each page that bakes anything gains ONE decoration of kind `Flatten` (`MutationSink::addPageDecorations`, Stage 7 D7-7's
// shape): a stream of its own, marked with this command's key, drawing each baked annotation's own appearance. A field
// whose every widget is baked leaves `/AcroForm` with them -- the sink's to write. The revert takes the decoration out and
// lists every annotation again where it was, with its identity, its thread and its status: the delete's undo.
//
// The key is made when the command is, and travels in its journal line, so a replay draws under the same mark. What the
// person is told is `report()`, valid after `apply()`.

#ifndef RAWPAGE_CORE_CMD_COMMANDS_FLATTENCOMMANDS_H
#define RAWPAGE_CORE_CMD_COMMANDS_FLATTENCOMMANDS_H

#include "core/cmd/Command.h"
#include "core/doc/Flatten.h"
#include "core/doc/Scope.h"

#include <QJsonObject>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace rawpage::core {

class FlattenContentCommand final : public Command {
public:
    static constexpr QLatin1String kTypeId{"content.flatten"};

    explicit FlattenContentCommand(FlattenOptions options, QString key = {});
    const FlattenOptions& options() const noexcept { return options_; }
    const QString& key() const noexcept { return key_; }
    // What the last apply did -- zero before one.
    const FlattenReport& report() const noexcept { return report_; }

    QLatin1String typeId() const override { return kTypeId; }
    CatalogText name() const override;   // command.flatten.content
    // The pages its apply changed; before one, the whole document (an unknown scope rounds outward).
    Scope scope() const override;
    Operation operation() const override { return Operation::Annotate; }
    Status permitted(const Document& document) const override;   // annotating and editing pages, each page of the set
    std::optional<Error> refusal() const override { return refusal_; }
    bool apply(Document& document, MutationSink& sink) override;
    bool revert(Document& document, MutationSink& sink) override;

    QJsonObject serialize() const override;   // {"type", "key", "options": {...}}
    static Result<std::unique_ptr<Command>> deserialize(const QJsonObject& json);

private:
    FlattenOptions options_;
    QString key_;
    FlattenReport report_;
    std::optional<Error> refusal_;
    std::vector<std::pair<AnnotationPlacement, Annotation>> removed_;
    std::vector<int> decorated_;
    bool applied_ = false;
};

} // namespace rawpage::core

#endif // RAWPAGE_CORE_CMD_COMMANDS_FLATTENCOMMANDS_H
