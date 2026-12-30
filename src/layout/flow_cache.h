#pragma once

#include "layout/inline_content_cache.h"
#include "layout/leaves.h"
#include "layout/line_breaker.h"
#include "layout/row_store.h"
#include "layout/shaped_store.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>

namespace de {

// A leaf with its lines, ready to be put on pages. Immutable; any thread may read what it holds.
struct Flow {
    Ref<ParagraphProps> props;    // resolved; those of a box for an opaque block are empty
    Ref<InlineContent> content;   // null for a box
    Ref<ParagraphLayout> layout;  // never null
    Ref<RunProps> labelLook = {}; // resolved, of the list label; null without one
};

// Remembered lines, for FlowCaches on any threads. When it is full, those go that the document at hand does
// not have, and if that is not enough, new ones are not kept: a pass goes from the front to the back, so to
// drop old ones for them would lose each line just before the next pass wants it. Its mutex is held only to
// look something up or to put it in.
class LineStore {
public:
    static constexpr std::size_t defaultBytes = std::size_t{128} << 20U; // of lines and what they are of

    explicit LineStore(std::size_t maxBytes = defaultBytes) : maxBytes_(maxBytes) {}

    std::size_t bytes() const; // an estimate, without the rows and what is shaped
    RowStore& rows() { return rows_; }
    ShapedStore& shaped() { return shaped_; }

private:
    friend class FlowCache;
    struct Entry { // immutable once it is here
        Ref<Paragraph> paragraph;
        Flow flow;
        Ref<RunProps> mark; // resolved
        std::optional<ListLabel> label;
        Emu defaultTabStop = 0, width = 0;
        std::uint32_t notesBefore = 0;
        NumberFormat noteFormat = NumberFormat::Decimal;
        std::size_t bytes = 0;
        std::optional<ContentWidths> content; // if a table asked for it; the lines may be missing then
    };
    Ref<Entry> find(const Paragraph& paragraph) const;    // null if there is none
    void put(Ref<Entry> entry, const Document& document); // which the paragraph is of

    mutable std::mutex mutex_; // of the next three
    std::size_t bytes_ = 0;
    std::size_t offered_ = 0; // bytes since lines were last looked for that can go
    std::unordered_map<const Paragraph*, Ref<Entry>> entries_;
    const std::size_t maxBytes_;
    RowStore rows_;
    ShapedStore shaped_;
};

// Makes the lines of leaves, and remembers them by the paragraph, which it keeps alive. The result is always
// what breaking the paragraph again would give: remembered lines count only while everything they depend on
// is the same, by value. So a new style sheet or list costs new lines only where it changes something.
//
// One thread at a time may use it, the one of its shaper: the user interface and the layout worker each have
// their own, with one store for both. Then neither makes lines that the other has made. A cache holds about
// 16 MB at most besides its store.
class FlowCache {
public:
    // The shaper must outlive the cache. The store is never null.
    explicit FlowCache(TextShaper& shaper, std::shared_ptr<LineStore> lines = std::make_shared<LineStore>())
        : shaper_(shaper), lines_(std::move(lines)), remembering_(shaper_, lines_->shaped()) {}

    // The leaf is one of this document. `notesBefore` is the number of the note before it. From another
    // offset than 0 on, see breakLines(), the lines are not remembered, only what is shaped.
    Flow get(const Document& document, const DerivedData& derived, const Leaf& leaf, Emu width,
             std::uint32_t notesBefore, std::uint32_t fromOffset = 0);
    // The same beside floats, see breakLinesAround(); not remembered either. An opaque block stands below
    // them.
    Flow around(const Document& document, const DerivedData& derived, const Leaf& leaf, Emu width,
                std::uint32_t notesBefore, std::uint32_t fromOffset, const LineRoom& room);
    // How wide the text of a paragraph is. Its notes count as if they were the first ones: else a new note
    // could change the columns of all tables behind it.
    ContentWidths widths(const Document& document, const DerivedData& derived, const Leaf& leaf);
    // Whether the leaf is a paragraph of which all is hidden, its mark too, so that pages leave it out.
    bool isHidden(const Document& document, const DerivedData& derived, const Leaf& leaf);
    // Only the resolved properties of a paragraph; empty for a box.
    Ref<ParagraphProps> props(const Document& document, const Leaf& leaf);
    // Only the text of a paragraph.
    Ref<InlineContent> content(const Document& document, const DerivedData& derived, const Leaf& leaf);

    // How wide this part of the text is, from `begin` up to `end`, when nothing is beside it.
    Emu textWidth(const InlineContent& content, std::uint32_t begin, std::uint32_t end);

    // The properties of tables, rows and cells, with the same memory of styles.
    StyleResolver& resolver() { return resolver_; }
    RowStore& rows() { return lines_->rows(); }

private:
    using Entry = LineStore::Entry;
    // All but the lines and their width.
    Entry entryOf(const Document& document, const DerivedData& derived, const Leaf& leaf,
                  std::uint32_t notesBefore);
    static ParagraphInput inputOf(const Entry& entry);
    static bool hasSameText(const Entry& a, const Entry& b);
    // In a table, text gets another width when that of another cell changes, so what is shaped is kept.
    TextShaper& shaperFor(const Leaf& leaf) { return leaf.place.table ? remembering_ : shaper_; }
    Ref<Line> boxFor(const Document& document, const OpaqueBlock& block, Emu width);

    TextShaper& shaper_;
    std::shared_ptr<LineStore> lines_;
    RememberingShaper remembering_;
    StyleResolver resolver_;
    InlineContentCache contents_{std::size_t{16} << 20U};
};

} // namespace de
