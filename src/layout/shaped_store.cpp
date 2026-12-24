#include "layout/shaped_store.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

namespace de {

namespace {

// About how much memory shaped text takes with its key: a cluster and a glyph for each code unit, and the
// fonts.
std::size_t sizeOf(std::u16string_view text, std::span<const StyledSpan> spans) {
    return 600 + 80 * text.size() + 2 * sizeof(StyledSpan) * spans.size();
}

} // namespace

std::size_t ShapedStore::bytes() const {
    const std::scoped_lock lock(mutex_);
    return newerBytes_ + olderBytes_;
}

Ref<ShapedText> ShapedStore::get(TextShaper& shaper, std::u16string_view text,
                                 std::span<const StyledSpan> spans, Direction base) {
    std::size_t key = std::hash<std::u16string_view>()(text);
    for (const StyledSpan& span : spans) // the same word in another size, or bold
        key =
            key * 31 + static_cast<std::size_t>(span.font.size) + static_cast<std::size_t>(span.font.weight);
    Entries gone; // goes when the mutex is free again
    {
        const std::scoped_lock lock(mutex_);
        for (const Entries* entries : {&newer_, &older_}) {
            const auto found = entries->find(key);
            if (found == entries->end() || found->second->text != text || found->second->base != base ||
                !std::ranges::equal(found->second->spans, spans))
                continue;
            Ref<Entry> entry = found->second;
            if (entries == &older_)
                insert(key, entry, gone);
            return entry->shaped;
        }
    }
    Entry entry{std::u16string(text),
                {spans.begin(), spans.end()},
                base,
                shaper.shape(text, spans, base),
                sizeOf(text, spans)};
    Ref<ShapedText> result = entry.shaped;
    auto made = std::make_shared<const Entry>(std::move(entry));
    const std::scoped_lock lock(mutex_);
    insert(key, std::move(made), gone);
    return result;
}

void ShapedStore::insert(std::size_t key, Ref<Entry> entry, Entries& gone) {
    const std::size_t bytes = entry->bytes;
    if (bytes > maxBytes_)
        return;
    if (const auto found = newer_.find(key); found != newer_.end()) {
        newerBytes_ -= found->second->bytes;
        gone.insert(newer_.extract(found));
    }
    if (newerBytes_ + bytes > maxBytes_) {
        gone.merge(older_);
        older_ = std::exchange(newer_, {});
        olderBytes_ = std::exchange(newerBytes_, 0);
    }
    newer_.emplace(key, std::move(entry));
    newerBytes_ += bytes;
}

} // namespace de
