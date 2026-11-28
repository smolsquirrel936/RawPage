// ui/dialogs/TagDialogs -- the questions the tag commands ask. Stage 7 T18, decisions D7-10 and D7-48
// (`Stage7-Assembly-Plan.md` §3).
//
// Each COLLECTS PARAMETERS and constructs nothing (CLAUDE.md's standing rule): the type an element becomes, where an
// element goes, a language, and the file a tree is exported to -- `ui/shell/MainWindowTags.cpp` turns the answer into a
// command, or into the export. Each answers `nullopt` with nobody to ask (convention 16 -- the action is disabled there,
// `canAsk`), and a case installs its answer.

#ifndef RAWPAGE_UI_DIALOGS_TAGDIALOGS_H
#define RAWPAGE_UI_DIALOGS_TAGDIALOGS_H

#include "core/doc/TagTree.h"

#include <QString>

#include <functional>
#include <optional>
#include <utility>
#include <vector>

class QWidget;

namespace rawpage::ui {

// THE TYPE AN ELEMENT BECOMES -- the standard types, then the role map's own, the element's own type first selected.
class TagTypeDialog {
public:
    static bool canAsk();
    static std::optional<QString> ask(QWidget* parent, const core::TagTree& tree, core::TagElementId id);
    using Answer = std::function<std::optional<QString>(const std::vector<QString>& choices, const QString& current)>;
    static void setAnswerForTesting(Answer answer);
    // What the list offers, in order: every standard type, then each role-map type that is not one.
    static std::vector<QString> choices(const core::TagTree& tree);
};

// WHERE AN ELEMENT GOES -- a new parent (the document, or an element that is neither it nor under it) and its place
// among that parent's element kids, 0 ... their count.
class TagMoveDialog {
public:
    struct Choice {
        core::TagElementId parent = core::kTagRoot;
        int position = 0;
        friend bool operator==(const Choice&, const Choice&) = default;
    };
    static bool canAsk();
    static std::optional<Choice> ask(QWidget* parent, const core::TagTree& tree, core::TagElementId id);
    using Answer = std::function<std::optional<Choice>(const std::vector<core::TagElementId>& parents)>;
    static void setAnswerForTesting(Answer answer);
    // The parents offered, in the pane's order: the document first, then every editable element `id` is not above.
    static std::vector<core::TagElementId> parents(const core::TagTree& tree, core::TagElementId id);
};

// A LANGUAGE -- for an element, or (`kTagRoot`) for the document. Empty clears it; a language the commands refuse is
// refused here, before any command (`core::isWritableLanguage`).
class TagLanguageDialog {
public:
    static bool canAsk();
    static std::optional<QString> ask(QWidget* parent, const core::TagTree& tree, core::TagElementId id);
    using Answer = std::function<std::optional<QString>(const QString& current)>;
    static void setAnswerForTesting(Answer answer);
};

// THE EXPORT'S FILE -- its path, and the syntax from its extension: `.xml` XML, anything else the indented text.
class TagExportDialog {
public:
    static bool canAsk();
    static std::optional<std::pair<QString, core::TagExportFormat>> ask(QWidget* parent);
    using Answer = std::function<std::optional<std::pair<QString, core::TagExportFormat>>()>;
    static void setAnswerForTesting(Answer answer);
};

} // namespace rawpage::ui

#endif // RAWPAGE_UI_DIALOGS_TAGDIALOGS_H
