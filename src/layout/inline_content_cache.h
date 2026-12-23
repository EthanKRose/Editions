#pragma once

#include "layout/inline_content.h"

#include <cstddef>
#include <unordered_map>

namespace de {

bool operator==(const TablePlace&, const TablePlace&); // the table by its identity

// About how much memory a paragraph takes with its display text, in time in proportion to it.
std::size_t sizeOf(const Paragraph& paragraph, const InlineContent& content);

// Remembers the display text of paragraphs by their pointers, which it keeps alive, so that no other
// paragraph can take their place. One thread at a time may use it: the user interface and the layout worker
// each have their own. What it returns is shared and stays valid without it.
//
// The result is always what inlineContent() gives for the same arguments. An entry counts only for the style
// sheet and numbering, the view and the place in a table it was made for, and only while each field of the
// paragraph has the value that it shows; looking that up takes time in proportion to what the fields show.
class InlineContentCache {
public:
    static constexpr std::size_t defaultBytes = std::size_t{64} << 20U;

    // Holds about `maxBytes` at most, counting the paragraphs. It is emptied when that is full.
    explicit InlineContentCache(std::size_t maxBytes = defaultBytes) : maxBytes_(maxBytes) {}

    Ref<InlineContent> get(const Document& document, const Ref<Paragraph>& paragraph,
                           const DerivedData& derived, RevisionView view, StyleResolver& resolver,
                           const TablePlace& place = {});

    std::size_t size() const { return entries_.size(); }
    std::size_t bytes() const { return bytes_; } // an estimate

private:
    struct Entry {
        Ref<Paragraph> paragraph;
        Ref<InlineContent> content;
        RevisionView view = RevisionView::AllMarkup;
        TablePlace place;
        std::size_t bytes = 0;
    };

    std::size_t maxBytes_, bytes_ = 0;
    std::unordered_map<const Paragraph*, Entry> entries_;
    Ref<StyleSheet> styles_;
    Ref<Numbering> numbering_;
};

} // namespace de
