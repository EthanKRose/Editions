#include "layout/comparison.h"

#include "core/style/resolver.h"
#include "layout/inline_content_cache.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace de {

namespace {

class Comparison {
public:
    Comparison(const LayoutState& before, const LayoutState& after) : before_(before), after_(after) {}

    Unchanged run() {
        const std::vector<Leaf>&a = before_.leaves->all, &b = after_.leaves->all;
        const std::size_t count = std::min(a.size(), b.size());
        Unchanged result;
        if (before_.document.styles != after_.document.styles ||
            before_.document.settings->defaultTabStop != after_.document.settings->defaultTabStop)
            return result;
        while (result.front < count && isSame(a[result.front], b[result.front]))
            ++result.front;
        while (result.front + result.back < count &&
               isSame(a[a.size() - 1 - result.back], b[b.size() - 1 - result.back]))
            ++result.back;
        return result;
    }

private:
    bool isSame(const Leaf& a, const Leaf& b) {
        if (!a.paragraph != !b.paragraph || !(a.place == b.place) ||
            !isEqual(before_.leaves->sections[a.section], after_.leaves->sections[b.section]))
            return false;
        if (!a.paragraph)
            return a.opaque == b.opaque;
        return *a.paragraph == *b.paragraph && hasSameList(a) &&
               (!a.hasFields || hasSameValues(**a.paragraph));
    }

    // Whether the lists do the same to a paragraph that is the same.
    bool hasSameList(const Leaf& leaf) {
        const Paragraph& paragraph = **leaf.paragraph;
        if (before_.derived.labels != after_.derived.labels) {
            const ListLabel* a = before_.derived.label(paragraph.id);
            const ListLabel* b = after_.derived.label(paragraph.id);
            if (!a != !b || (a && !(*a == *b)))
                return false;
        }
        if (before_.document.numbering == after_.document.numbering)
            return true;
        const auto isSameIn = [&](const auto& resolve) {
            return isEqual(resolve(resolverBefore_, before_.document),
                           resolve(resolverAfter_, after_.document));
        };
        return isSameIn([&](StyleResolver& resolver, const Document& document) {
                   return resolver.paragraph(document, paragraph.props, leaf.place);
               }) &&
               isSameIn([&](StyleResolver& resolver, const Document& document) {
                   return resolver.label(document, paragraph.props, paragraph.mark.props, leaf.place);
               });
    }

    bool hasSameValues(const Paragraph& paragraph) const {
        for (std::uint32_t i = 0; i < paragraph.text.size(); ++i) {
            if (paragraph.text[i] != u'\uFFFC')
                continue;
            const FieldValue* a = before_.derived.value(paragraph.id, i);
            const FieldValue* b = after_.derived.value(paragraph.id, i);
            if (!a != !b || (a && *a != *b))
                return false;
        }
        return true;
    }

    const LayoutState &before_, &after_;
    StyleResolver resolverBefore_, resolverAfter_;
};

} // namespace

Unchanged unchangedLeaves(const LayoutState& before, const LayoutState& after) {
    return Comparison(before, after).run();
}

} // namespace de
