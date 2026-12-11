#include "core/export/ExportPlan.h"

#include "core/doc/Attachments.h"

#include <QHash>

#include <algorithm>
#include <cmath>

namespace rawpage::core::exporting {
namespace {

Error refused(const char* key, QString context = {})
{
    return Error{ErrorCode::InvalidArgument, QLatin1String(key), std::move(context)};
}

} // namespace

QString expandName(const QString& pattern, const QString& stem, int number, int width, const QString& label)
{
    QString safeLabel = label.isEmpty() ? QString::number(number) : label;
    for (QChar& c : safeLabel)
        if (c == QLatin1Char('/') || c == QLatin1Char('\\') || c == QLatin1Char(':')) c = QLatin1Char('_');
    QString name = pattern;
    name.replace(QLatin1String("{name}"), stem);
    name.replace(QLatin1String("{page}"), QStringLiteral("%1").arg(number, width, 10, QLatin1Char('0')));
    name.replace(QLatin1String("{label}"), safeLabel);
    return name;
}

Result<std::vector<PlannedPicture>> plan(const PictureRequest& request, const std::vector<QString>& labels)
{
    const int count = static_cast<int>(labels.size());
    if (request.pages.empty()) return refused("error.export.noPages");
    for (const int page : request.pages)
        if (page < 0 || page >= count) return refused("error.export.noPages", QString::number(page + 1));
    if (request.encoding.dpi < kMinExportDpi || request.encoding.dpi > kMaxExportDpi)
        return refused("error.export.badDpi", QString::number(request.encoding.dpi));
    if (request.multiPage && request.encoding.format != ImageFormat::Tiff) return refused("error.export.multiPageTiffOnly");
    if (request.region) {
        if (request.pages.size() != 1) return refused("error.export.regionOnePage");
        const ShownRect& r = *request.region;
        if (!(r.width > 0.0) || !(r.height > 0.0) || !std::isfinite(r.x) || !std::isfinite(r.y)) return refused("error.export.emptyRegion");
    }
    if (request.pattern.trimmed().isEmpty()) return refused("error.export.emptyPattern");

    const int width = static_cast<int>(QString::number(std::max(1, count)).size());
    const QString suffix = QString::fromLatin1(imageFormatSuffix(request.encoding.format).data(),
                                               static_cast<qsizetype>(imageFormatSuffix(request.encoding.format).size()));
    const auto nameOf = [&](int page) {
        return safeFileName(expandName(request.pattern, request.stem, page + 1, width, labels[static_cast<std::size_t>(page)]) + suffix);
    };

    std::vector<PlannedPicture> files;
    if (request.multiPage || request.region) {
        files.push_back(PlannedPicture{nameOf(request.pages.front()), request.pages});
        return files;
    }
    // AS WINDOWS COMPARES NAMES: case folded. The first page to take a name keeps it; the second refuses the export.
    QHash<QString, int> taken;
    std::vector<int> seen;
    for (const int page : request.pages) {
        if (std::find(seen.begin(), seen.end(), page) != seen.end()) continue;   // a page asked twice is drawn once
        seen.push_back(page);
        const QString name = nameOf(page);
        const QString key = name.toCaseFolded();
        if (const auto other = taken.constFind(key); other != taken.constEnd())
            return refused("error.export.namesCollide", QStringLiteral("%1 %2 %3").arg(other.value() + 1).arg(page + 1).arg(name));
        taken.insert(key, page);
        files.push_back(PlannedPicture{name, {page}});
    }
    return files;
}

std::vector<QString> existing(const std::vector<PlannedPicture>& files, const std::function<bool(const QString& name)>& exists)
{
    std::vector<QString> out;
    if (!exists) return out;
    for (const PlannedPicture& file : files)
        if (exists(file.name)) out.push_back(file.name);
    return out;
}

} // namespace rawpage::core::exporting
