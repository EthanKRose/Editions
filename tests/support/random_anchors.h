#pragma once

#include "core/edit/step.h"
#include "core/text/legal_text.h"
#include "support/build.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace de::test {

// Makes random valid SetAnchor steps: ranges of all kinds that overlap, touch, nest, are collapsed or go over
// paragraphs. Comment 1 must exist.
class RandomAnchors {
public:
    explicit RandomAnchors(std::uint32_t seed) : random_(seed) {}

    SetAnchor next(const Document& document) {
        const std::size_t count = document.anchors->size();
        const std::size_t action = count == 0 ? 3 : pick(6);
        const AnchorRecord chosen = count == 0 ? AnchorRecord{} : document.anchors->at(pick(count));
        const AnchorId old = chosen.anchor.id;
        if (action == 0)
            return {old, {}};
        if (action == 1) {
            AnchorRecord renamed = chosen;
            renamed.payload = payload(renamed.anchor.kind);
            return {old, renamed};
        }
        return add(document, action == 2 || count >= 20 ? old : AnchorId{nextId_++});
    }

private:
    std::size_t pick(std::size_t count) { return static_cast<std::size_t>(random_() % count); }

    Ref<AnchorPayload> payload(AnchorKind kind) {
        AnchorPayload result;
        const std::size_t number = pick(1000);
        if (kind == AnchorKind::Bookmark && number % 3 == 0) // hidden, and in many documents
            result.name = u"_Toc00000000" + std::u16string(1, static_cast<char16_t>(u'1' + number / 3 % 4));
        else if (kind == AnchorKind::Bookmark)
            // Often the same ones, also but for their case.
            result.name = std::u16string(1 + number % 9,
                                         static_cast<char16_t>((number % 5 < 2 ? u'A' : u'a') + number % 26));
        else if (kind == AnchorKind::CommentRange)
            result.comment = {1};
        else
            result.xml = ref(OpaqueXml{std::to_string(number), {}, {}, {}, {}});
        return ref(std::move(result));
    }

    SetAnchor add(const Document& document, AnchorId id) {
        const auto stories = document.stories->all();
        std::vector<Ref<Paragraph>> paragraphs;
        eachNode(stories[pick(stories.size())]->blocks, [&paragraphs](const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
                paragraphs.push_back(node);
        });
        const auto kind = static_cast<AnchorKind>(pick(4));
        const std::size_t first = pick(paragraphs.size());
        const std::size_t last = kind == AnchorKind::InlineWrapper || pick(2) == 0
                                     ? first
                                     : std::min(first + pick(4), paragraphs.size() - 1);
        Anchor anchor{id, kind, placeIn(*paragraphs[first], document), placeIn(*paragraphs[last], document)};
        if (kind == AnchorKind::InlineWrapper && pick(2) == 0)
            touchAnother(anchor, document);
        if (first == last && anchor.start.offset > anchor.end.offset)
            std::swap(anchor.start, anchor.end);
        if (kind == AnchorKind::InlineWrapper && crosses(anchor, document))
            anchor.end = anchor.start;
        return {id, AnchorRecord{anchor, payload(kind)}};
    }

    // Moves the anchor to the end of another InlineWrapper, with as many units as there are, up to 3.
    void touchAnother(Anchor& anchor, const Document& document) {
        const Paragraphs paragraphs = paragraphsOf(document);
        for (const Anchor& other : document.anchors->anchors()) {
            const std::u16string& text = paragraphs.at(other.end.block)->text;
            if (other.kind != AnchorKind::InlineWrapper || other.id == anchor.id ||
                other.start == other.end || other.end.offset == text.size())
                continue;
            const std::size_t end = std::min<std::size_t>(other.end.offset + 1 + pick(3), text.size());
            anchor.start = other.end;
            anchor.end = {other.end.block,
                          static_cast<std::uint32_t>(end + (insideSurrogatePair(text, end) ? 1 : 0))};
            return;
        }
    }

    // Often where another anchor starts or ends.
    Position placeIn(const Paragraph& paragraph, const Document& document) {
        std::vector<Position> others;
        for (const Anchor& each : document.anchors->anchors())
            for (const Position& end : {each.start, each.end})
                if (end.block == paragraph.id)
                    others.push_back(end);
        if (!others.empty() && pick(2) == 0)
            return others[pick(others.size())];
        const std::size_t offset = pick(paragraph.text.size() + 1);
        return {paragraph.id,
                static_cast<std::uint32_t>(offset - (insideSurrogatePair(paragraph.text, offset) ? 1 : 0))};
    }

    static bool crosses(const Anchor& anchor, const Document& document) {
        const auto overlaps = [](const Anchor& a, const Anchor& b) {
            return a.start.offset < b.start.offset && b.start.offset < a.end.offset &&
                   a.end.offset < b.end.offset;
        };
        return std::ranges::any_of(document.anchors->anchors(), [&](const Anchor& other) {
            return other.kind == AnchorKind::InlineWrapper && other.id != anchor.id &&
                   other.start.block == anchor.start.block &&
                   (overlaps(anchor, other) || overlaps(other, anchor));
        });
    }

    std::mt19937 random_;
    std::uint64_t nextId_ = 1;
};

} // namespace de::test
