#include "layout/row_store.h"

#include <utility>

namespace de {

namespace {

// How many cells an entry counts for, with those of tables in it.
std::size_t weightOf(const RowEntry& entry) {
    std::size_t result = entry.row->cells.size() + 1;
    if (entry.layout)
        for (const RowCell& cell : entry.layout->cells)
            result += cell.content->items.size() + cell.content->cells.size();
    return result;
}

} // namespace

Ref<RowEntry> RowStore::find(const Row& row) {
    Entries gone; // goes when the mutex is free again
    const std::scoped_lock lock(mutex_);
    if (const auto found = newer_.find(&row); found != newer_.end())
        return found->second;
    const auto found = older_.find(&row);
    if (found == older_.end())
        return nullptr;
    Ref<RowEntry> result = found->second;
    insert(result, gone);
    return result;
}

void RowStore::put(Ref<RowEntry> entry) {
    Entries gone;
    const std::scoped_lock lock(mutex_);
    insert(std::move(entry), gone);
}

void RowStore::insert(Ref<RowEntry> entry, Entries& gone) {
    const Row* key = entry->row.get(); // which the entry keeps alive
    const std::size_t cells = weightOf(*entry);
    if (const auto found = newer_.find(key); found != newer_.end()) {
        cells_ += cells;
        cells_ -= weightOf(*found->second);
        std::swap(gone[key], found->second);
        found->second = std::move(entry);
        return;
    }
    if (cells_ + cells > maxCells_) {
        gone = std::exchange(older_, std::exchange(newer_, {}));
        cells_ = 0;
    }
    newer_.emplace(key, std::move(entry));
    cells_ += cells;
}

} // namespace de
