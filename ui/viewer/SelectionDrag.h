// ui/viewer/SelectionDrag -- dragging the selection out of the window. Stage 8 T19, decision D8-31
// (`Stage8-SaveExport-Plan.md` §3.8), guide cases A-101 and A-102 (`Stage8-SaveExport-Testing-Guide.md` §5.21).
//
// ---------------------------------------------------------------------------------------------
// A DRAG OFFERS WHAT A COPY OFFERS, AND NOTHING ELSE
// ---------------------------------------------------------------------------------------------
// A drag is the second way to hand the clipboard's data over, so it is BUILT BY THE COPY'S OWN CODE:
// a text selection's by `SelectionOverlay::mimeDataFor` (plain text, and HTML that carries a column's
// cells as a table -- Stage 5 D5-10), a snapshot's by `imageData`, which is what `QClipboard::setImage`
// makes, and the thumbnails' by the window's page copy (`MainWindow::outgoingPages`). Nothing here
// decides what a flavour holds.
//
// ---------------------------------------------------------------------------------------------
// MADE WHEN THE DROP ASKS FOR IT
// ---------------------------------------------------------------------------------------------
// The thumbnails' PDF is a FILE, and a file costs a whole document's assembly. `DeferredMimeData`
// names its formats when the drag starts and makes a format's bytes only the first time a target
// asks -- on Windows the target's `IDataObject::GetData`, which Qt's OLE bridge turns into
// `retrieveData` here. A drag dropped back on a thumbnail pane, or abandoned over the desktop,
// makes nothing. A target that inspects what it would get before the drop (Explorer reads the file
// list when the pointer enters it) has asked, and is answered.
//
// ---------------------------------------------------------------------------------------------
// ALWAYS A COPY
// ---------------------------------------------------------------------------------------------
// A text or a snapshot drag offers `Qt::CopyAction` alone. The thumbnails' drag also offers a move,
// because within its own pane a drag reorders pages (Stage 7 D7-13) -- and what a target outside the
// pane does with a move is its own business: the pane never reads `exec`'s result, so no drop
// elsewhere changes the document.
//
// ---------------------------------------------------------------------------------------------
// THE RUNNER, AND WHAT A CASE THEREFORE DOES NOT COVER (convention 19)
// ---------------------------------------------------------------------------------------------
// `QDrag::exec` is a nested event loop driven by the platform's drag machinery, which an offscreen
// case cannot drive. `run` is the one place a drag starts, and a case installs a RUNNER in its place
// that receives the data exactly as `exec` would and plays the target. What that leaves to the guide's
// M-11: Windows' OLE conversion of each flavour (CF_HTML, CF_DIB, CF_HDROP), and what Word, Excel,
// PowerPoint and Explorer do with them.
//
// It holds no catalog key (`ui/viewer/` holds none).

#ifndef RAWPAGE_UI_VIEWER_SELECTIONDRAG_H
#define RAWPAGE_UI_VIEWER_SELECTIONDRAG_H

#include <QByteArray>
#include <QMimeData>
#include <QString>
#include <QStringList>

#include <Qt>

#include <functional>
#include <optional>
#include <vector>

class QImage;
class QObject;

namespace rawpage::ui {

// A `QMimeData` some of whose formats are made only when a target asks for them -- once each, and kept.
class DeferredMimeData final : public QMimeData {
    Q_OBJECT

public:
    using Maker = std::function<QByteArray()>;

    // `format` is offered from now on; `make` runs the first time its data is asked for. An empty answer is
    // kept as empty -- a target asking again is not a second attempt at a document that would not assemble.
    void defer(const QString& format, Maker make);

    QStringList formats() const override;
    bool hasFormat(const QString& format) const override;

    // Whether `format`'s bytes have been made -- for a case's "made only when asked" (A-101).
    bool made(const QString& format) const;

protected:
    QVariant retrieveData(const QString& format, QMetaType type) const override;

private:
    struct Deferred {
        QString format;
        Maker make;
        mutable std::optional<QByteArray> bytes;
    };
    std::vector<Deferred> deferred_;
};

namespace selectiondrag {

// What a snapshot's picture is offered as: what `QClipboard::setImage` puts on the clipboard. The caller owns it.
QMimeData* imageData(const QImage& image);

// Plays the drag: `QDrag::exec` from `source`, or the installed runner. Takes ownership of `data`.
// Returns the action the target took (`Qt::IgnoreAction` when none did).
Qt::DropAction run(QObject* source, QMimeData* data, Qt::DropActions supported, Qt::DropAction proposed);

// A CASE'S TARGET, in place of `QDrag::exec` (see the header). Empty restores `exec`. Returns the runner it replaced.
using Runner = std::function<Qt::DropAction(QObject* source, QMimeData& data, Qt::DropActions supported, Qt::DropAction proposed)>;
Runner setRunner(Runner runner);

// How many drags `run` has started since the process began -- a case's "no drag started" (A-102).
int started() noexcept;

} // namespace selectiondrag

} // namespace rawpage::ui

#endif // RAWPAGE_UI_VIEWER_SELECTIONDRAG_H
