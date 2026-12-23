#include "layout/layout_state.h"

#include <algorithm>

namespace de {

namespace {

template <class T> bool isEqual(const Ref<T>& a, const Ref<T>& b) { return a == b || (a && b && *a == *b); }

} // namespace

bool operator==(const PlacedLine& a, const PlacedLine& b) { return a.y == b.y && isEqual(a.line, b.line); }

bool operator==(const Fragment& a, const Fragment& b) {
    return a.block == b.block && isEqual(a.props, b.props) && a.lines == b.lines &&
           isEqual(a.content, b.content);
}

bool operator==(const Checkpoint& a, const Checkpoint& b) {
    return a.block == b.block && a.offset == b.offset && a.linesBefore == b.linesBefore &&
           a.notesBefore == b.notesBefore && a.isAfterBreak == b.isAfterBreak &&
           isEqual(a.section, b.section);
}

bool operator==(const PlacedFragment& a, const PlacedFragment& b) {
    return a.origin == b.origin && isEqual(a.fragment, b.fragment);
}

bool operator==(const PageLayout& a, const PageLayout& b) {
    return a.start == b.start && a.end == b.end && a.width == b.width && a.height == b.height &&
           a.body == b.body && a.items == b.items;
}

bool operator==(const LayoutState& a, const LayoutState& b) {
    return std::ranges::equal(a.pages, b.pages, isEqual<PageLayout>);
}

} // namespace de
