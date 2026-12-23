#include "ui/viewer/SelectionDrag.h"

#include "core/Log.h"

#include <QDrag>
#include <QImage>
#include <QObject>
#include <QUrl>
#include <QVariant>

#include <algorithm>
#include <memory>

namespace rawpage::ui {

// =====================================================================================================
// DeferredMimeData
// =====================================================================================================

void DeferredMimeData::defer(const QString& format, Maker make)
{
    for (Deferred& d : deferred_)
        if (d.format == format) {
            d.make = std::move(make);
            d.bytes.reset();
            return;
        }
    deferred_.push_back(Deferred{format, std::move(make), std::nullopt});
}

QStringList DeferredMimeData::formats() const
{
    QStringList out = QMimeData::formats();
    for (const Deferred& d : deferred_)
        if (!out.contains(d.format)) out << d.format;
    return out;
}

bool DeferredMimeData::hasFormat(const QString& format) const
{
    // NAMED, NOT MADE: Qt's converters ask `hasFormat` to list what the drag offers, and that must cost nothing.
    for (const Deferred& d : deferred_)
        if (d.format == format) return true;
    return QMimeData::hasFormat(format);
}

bool DeferredMimeData::made(const QString& format) const
{
    for (const Deferred& d : deferred_)
        if (d.format == format) return d.bytes.has_value();
    return false;
}

QVariant DeferredMimeData::retrieveData(const QString& format, QMetaType type) const
{
    for (const Deferred& d : deferred_) {
        if (d.format != format) continue;
        if (!d.bytes) {
            d.bytes = d.make ? d.make() : QByteArray();
            RAWPAGE_LOG_INFO(core::LogSubsystem::Ui) << "drag: made" << format << "on request --" << static_cast<int>(d.bytes->size())
                                                     << "bytes";
        }
        // A URL LIST ASKED FOR AS ONE -- `urls()`, which Qt's file-drop conversion calls -- is given as one: the bytes are
        // a `text/uri-list` (RFC 2483), a URL a line. Anything else is given the bytes.
        if (format == QLatin1String("text/uri-list")
            && (type.id() == QMetaType::QVariantList || type.id() == QMetaType::QUrl)) {
            QVariantList urls;
            for (const QByteArray& line : d.bytes->split('\n'))
                if (const QByteArray url = line.trimmed(); !url.isEmpty() && !url.startsWith('#')) urls << QUrl::fromEncoded(url);
            if (type.id() == QMetaType::QUrl) return urls.isEmpty() ? QVariant() : urls.front();
            return urls;
        }
        return *d.bytes;
    }
    return QMimeData::retrieveData(format, type);
}

// =====================================================================================================
// The drag
// =====================================================================================================

namespace selectiondrag {
namespace {

Runner& installed()
{
    static Runner runner;
    return runner;
}

int& startedCount()
{
    static int count = 0;
    return count;
}

} // namespace

QMimeData* imageData(const QImage& image)
{
    // `QClipboard::setImage`'s own shape, so the two hand over the same flavour: the image as image data, which
    // Qt's Windows platform publishes as a device-independent bitmap and PNG.
    auto* data = new QMimeData;
    data->setImageData(image);
    return data;
}

Qt::DropAction run(QObject* source, QMimeData* data, Qt::DropActions supported, Qt::DropAction proposed)
{
    if (data == nullptr) return Qt::IgnoreAction;
    ++startedCount();
    RAWPAGE_LOG_INFO(core::LogSubsystem::Ui) << "drag: started, offering" << data->formats().join(QStringLiteral(", "));
    if (const Runner& runner = installed()) {
        const std::unique_ptr<QMimeData> owned(data);
        return runner(source, *owned, supported, proposed);
    }
    // `QDrag` takes the data, and Qt deletes the drag once `exec` returns.
    auto* drag = new QDrag(source);
    drag->setMimeData(data);
    return drag->exec(supported, proposed);
}

Runner setRunner(Runner runner)
{
    Runner before = std::move(installed());
    installed() = std::move(runner);
    return before;
}

int started() noexcept
{
    return startedCount();
}

} // namespace selectiondrag

} // namespace rawpage::ui
