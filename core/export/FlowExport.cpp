#include "core/export/FlowExport.h"

#include "core/doc/Rewrite.h"
#include "core/export/RtfWriter.h"

#include <QFileInfo>

#include <map>

namespace rawpage::core {

FlowFiles FlowExport::render(const FlowDocument& flow, const FlowExportRequest& request)
{
    switch (request.format) {
    case FlowFormat::Text: {
        FlowFiles files;
        files.main = TextWriter::write(flow, request.textMode);
        return files;
    }
    case FlowFormat::Html:
        return HtmlWriter::write(flow, request.pictures, HtmlWriter::folderFor(QFileInfo(request.path).completeBaseName()));
    case FlowFormat::Rtf: {
        FlowFiles files;
        files.main = RtfWriter::write(flow);
        return files;
    }
    }
    return {};
}

Result<FlowExportReport> FlowExport::run(FlowExportRequest request, RewriteSource* source, const QString& sourceRefusal,
                                         const WriteFiles& write)
{
    FlowExportReport report;
    int left = 0;
    if (request.format != FlowFormat::Text) {
        if (source == nullptr || !sourceRefusal.isEmpty()) {
            report.picturesRefused = sourceRefusal.isEmpty() ? QStringLiteral("error.pdf.encrypted") : sourceRefusal;
        } else {
            std::vector<int> pages;
            for (const FlowPage& page : request.pages) pages.push_back(page.page);
            Result<FlowPictures> pictures = source->flowPictures(pages);
            if (!pictures) {
                report.picturesRefused = QString(pictures.error().messageKey);
            } else {
                std::map<int, FlowPage*> byPage;
                for (FlowPage& page : request.pages) byPage[page.page] = &page;
                for (FlowPicture& picture : pictures.value().pictures)
                    if (const auto at = byPage.find(picture.page); at != byPage.end()) at->second->pictures.push_back(std::move(picture));
                left = pictures.value().left;
            }
        }
    }
    FlowDocument flow = FlowBuilder::build(request.pages, request.title);
    flow.picturesLeft = left;
    const FlowFiles files = render(flow, request);
    Result<qint64> written = write(files, request.path, request.overwrite);
    if (!written) return written.error();
    report.path = request.path;
    report.bytes = written.value();
    report.pages = flow.pages;
    for (const FlowBlock& block : flow.blocks)
        if (block.kind != FlowKind::PageBreak) ++report.blocks;
    report.pictures = static_cast<int>(flow.pictures.size());
    report.picturesLeft = flow.picturesLeft;
    report.unmapped = flow.unmapped;
    report.furnitureLeftOut = flow.furnitureLeftOut;
    report.pagesUnread = flow.pagesUnread;
    return report;
}

} // namespace rawpage::core
