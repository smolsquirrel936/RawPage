// tests/unit/WalkedCorpus -- a corpus file opened by the first-party reader and walked, and its label. Stage 8 T3, shared
// by `tst_contentstream`, `tst_contentwalker` and, with the engine beside it, `tests/render/tst_walkerengine` and
// `tst_rasterbands`.

#ifndef RAWPAGE_TESTS_UNIT_WALKEDCORPUS_H
#define RAWPAGE_TESTS_UNIT_WALKEDCORPUS_H

#include "pdf/cos/XrefTable.h"
#include "pdf/cos/filters/Filter.h"
#include "pdf/ops/ContentWalker.h"
#include "pdf/ops/MutationSinkImpl.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rawpage::tests {

// Bytes opened as the backend opens them -- repaired where they must be -- or null where they cannot be.
struct FirstParty {
    std::string bytes;
    std::unique_ptr<pdf::ops::MutationSinkImpl> sink;

    static std::unique_ptr<FirstParty> of(std::string bytes)
    {
        auto out = std::make_unique<FirstParty>();
        out->bytes = std::move(bytes);
        auto sink = pdf::ops::MutationSinkImpl::open(std::string_view(out->bytes));
        if (!sink) return nullptr;
        out->sink = std::move(sink).value();
        return out;
    }
    static std::unique_ptr<FirstParty> ofCorpus(const QString& relative)
    {
        QFile file(QDir(QStringLiteral(RAWPAGE_CORPUS_DIR)).filePath(relative));
        if (!file.open(QIODevice::ReadOnly)) return nullptr;
        return of(file.readAll().toStdString());
    }
    pdf::cos::XrefTable& table() { return sink->table(); }
    // Every page's dictionary, in order.
    std::vector<long long> pages()
    {
        std::vector<long long> out;
        if (const auto walk = pdf::ops::PageOps::walk(table())) {
            for (const pdf::ops::PageEntry& page : walk.value().pages) out.push_back(page.number);
        }
        return out;
    }
};

inline QJsonObject corpusLabel(const QString& name)
{
    QFile file(QDir(QStringLiteral(RAWPAGE_CORPUS_DIR)).filePath(QStringLiteral("labels/%1.json").arg(name)));
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

// Every PDF of the corpus, by its path inside it, sorted.
inline std::vector<QString> corpusFiles()
{
    const QDir root(QStringLiteral(RAWPAGE_CORPUS_DIR));
    std::vector<QString> out;
    for (QDirIterator it(root.path(), {QStringLiteral("*.pdf")}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();)
        out.push_back(root.relativeFilePath(it.next()));
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace rawpage::tests

#endif // RAWPAGE_TESTS_UNIT_WALKEDCORPUS_H
