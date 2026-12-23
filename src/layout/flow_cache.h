#pragma once

#include "layout/inline_content_cache.h"
#include "layout/leaves.h"
#include "layout/line_breaker.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>

namespace de {

// A leaf with its lines, ready to be put on pages. Immutable; any thread may read what it holds.
struct Flow {
    Ref<ParagraphProps> props;    // resolved; those of a box for an opaque block are empty
    Ref<InlineContent> content;   // null for a box
    Ref<ParagraphLayout> layout;  // never null
    Ref<RunProps> labelLook = {}; // resolved, of the list label; null without one
};

// Makes the lines of leaves, and remembers them by the paragraph, which it keeps alive. The result is always
// what breaking the paragraph again would give: remembered lines count only while everything they depend on
// is the same, by value. So a new style sheet or list costs new lines only where it changes something.
//
// One thread at a time may use it, the one of its shaper: the user interface and the layout worker each have
// their own. It holds about 64 MB at most and is emptied when it is full.
class FlowCache {
public:
    static constexpr std::size_t defaultBytes = std::size_t{48} << 20U; // of lines and what they are of

    // The shaper must outlive the cache.
    explicit FlowCache(TextShaper& shaper, std::size_t maxBytes = defaultBytes)
        : shaper_(shaper), maxBytes_(maxBytes) {}

    // The leaf is one of this document. `notesBefore` is how many numbered notes are before it.
    Flow get(const Document& document, const DerivedData& derived, const Leaf& leaf, Emu width,
             std::uint32_t notesBefore);
    // Only the text of a paragraph.
    Ref<InlineContent> content(const Document& document, const DerivedData& derived, const Leaf& leaf);

    std::size_t bytes() const { return bytes_; } // of lines and what they are of; an estimate

private:
    struct Entry {
        Ref<Paragraph> paragraph;
        Flow flow;
        Ref<RunProps> mark; // resolved
        std::optional<ListLabel> label;
        Emu defaultTabStop = 0, width = 0;
        std::uint32_t notesBefore = 0;
        std::size_t bytes = 0;
    };
    static bool hasSameLines(const Entry& a, const Entry& b);
    Ref<Line> boxFor(const Document& document, const OpaqueBlock& block, Emu width);

    TextShaper& shaper_;
    std::size_t maxBytes_, bytes_ = 0;
    StyleResolver resolver_;
    InlineContentCache contents_{std::size_t{16} << 20U};
    std::unordered_map<const Paragraph*, Entry> entries_;
};

} // namespace de
