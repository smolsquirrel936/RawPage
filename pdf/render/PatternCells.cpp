// pdf/render/PatternCells -- implementation. Stage 8 guide I-11.

#include "pdf/render/PatternCells.h"

#include "pdf/cos/XrefTable.h"
#include "pdf/ops/ContentWalker.h"
#include "pdf/ops/PageOps.h"

#include <utility>

namespace rawpage::pdf::render {

PatternCells::PatternCells() = default;
PatternCells::~PatternCells() = default;

std::unique_ptr<PatternCells> PatternCells::of(QByteArray bytes, cos::XrefTable&& table)
{
    if (table.isEncrypted()) return nullptr;
    const auto walk = ops::PageOps::walk(table);   // the engine's order (Stage 3 guide A-29)
    if (!walk) return nullptr;
    std::unique_ptr<PatternCells> cells(new PatternCells());
    int index = 0;
    for (const ops::PageEntry& page : walk.value().pages) {
        if (ops::ContentWalker::declaresTilingPattern(table, page.number)) cells->declaring_.emplace(index, page.number);
        ++index;
    }
    if (cells->declaring_.empty()) return nullptr;
    cells->bytes_ = std::move(bytes);
    cells->table_ = std::make_unique<cos::XrefTable>(std::move(table));
    return cells;
}

PatternCell PatternCells::cellOf(int index)
{
    const std::lock_guard<std::mutex> guard(mutex_);
    if (const auto found = known_.find(index); found != known_.end()) return found->second;
    const auto declares = declaring_.find(index);
    if (declares == declaring_.end()) return {};
    ops::ContentWalker walker(*table_);
    walker.page(declares->second, index);
    const ops::PageUse& use = walker.use().pages.at(index);
    const PatternCell cell{use.cellWidth, use.cellHeight};
    known_.emplace(index, cell);
    return cell;
}

} // namespace rawpage::pdf::render
