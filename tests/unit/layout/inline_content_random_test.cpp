#include "core/text/graphemes.h"
#include "layout/inline_content.h"
#include "layout/inline_content_cache.h"
#include "property/start_document.h"
#include "support/fields.h"
#include "support/random_steps.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Checks the display text of random documents against a plain walk, one unit of the text at a time.

using namespace de;
using namespace de::test;

namespace {

class Walk {
public:
    Walk(const Document& document, const Paragraph& paragraph, const DerivedData& derived, RevisionView view)
        : document_(document), paragraph_(paragraph), derived_(derived), view_(view) {
        const Units units = unitsOf(paragraph.text, paragraph.runs, paragraph.objects);
        for (std::size_t i = 0; i < units.size(); ++i) {
            places.push_back(static_cast<std::uint32_t>(text.size()));
            const auto* field = std::get_if<Ref<Field>>(&units[i].object);
            const FieldValue* value = units[i].character == objectCharacter && field && isShown(units[i])
                                          ? derived_.value(paragraph.id, static_cast<std::uint32_t>(i))
                                          : nullptr;
            if (value)
                text += value->text;
            else
                add(units[i]);
        }
        places.push_back(static_cast<std::uint32_t>(text.size()));
    }

    std::u16string text;
    std::vector<std::uint32_t> places; // of each model offset in the text

private:
    bool isShown(const Unit& unit) {
        const Run& run = unit.attributes;
        return !resolver_.run(document_, paragraph_.props, run.props)->hidden.value_or(false) &&
               !(view_ == RevisionView::Final && run.marks && run.marks->deleted);
    }

    void add(const Unit& unit) {
        if (!isShown(unit))
            return;
        if (unit.character != objectCharacter) {
            text += unit.character;
        } else if (const auto* field = std::get_if<Ref<Field>>(&unit.object)) {
            const InlineSlice& saved = (*field)->cached;
            for (const Unit& inner : unitsOf(saved.text, saved.runs, saved.objects))
                add(inner);
        } else {
            const auto* opaque = std::get_if<Ref<OpaqueInline>>(&unit.object);
            if (!opaque || (*opaque)->role == MarkerRole::None)
                text += objectCharacter;
        }
    }

    const Document& document_;
    const Paragraph& paragraph_;
    const DerivedData& derived_;
    RevisionView view_;
    StyleResolver resolver_;
};

// Puts into a paragraph what start documents do not have: hidden text, clusters of which a part is hidden,
// and fields in fields.
void hideSome(Paragraph& paragraph, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    Units units = unitsOf(paragraph.text, paragraph.runs, paragraph.objects);
    for (std::size_t count = pick(4); count > 0; --count) {
        std::vector<Piece> pieces;
        for (std::size_t left = 1 + pick(5); left > 0; --left) {
            static const std::vector<std::u16string> texts{u"\u0301", u"\u200D", u"\U0001F469",
                                                           u"x",      u"\u05B0", u"\t"};
            Piece piece = r(texts[pick(texts.size())]);
            const std::size_t kind = pick(6);
            if (kind == 0) {
                Field inner, outer;
                inner.cached = slice(pieces);
                outer.cached =
                    slice({r(u"("), obj(std::move(inner)), r(u"h", only(&RunProps::hidden, true)), r(u")")});
                piece = obj(std::move(outer));
            }
            if (pick(3) == 0)
                piece.run.props = ref(only(&RunProps::hidden, true));
            if (pick(6) == 0)
                piece = deleted(piece);
            pieces.push_back(std::move(piece));
        }
        const InlineSlice added = slice(pieces);
        const Units fresh = unitsOf(added.text, added.runs, added.objects);
        std::size_t at = pick(units.size() + 1);
        if (at < units.size() && units[at].character >= 0xDC00 && units[at].character <= 0xDFFF)
            --at;
        units.insert(units.begin() + signedOf(at), fresh.begin(), fresh.end());
    }
    setContent(paragraph, units);
}

// Every rule of OffsetMap, by trying all offsets.
void checkMap(const OffsetMap& map, const std::u16string& model, const Walk& walk) {
    std::vector<std::uint32_t> stops{0};
    while (stops.back() < model.size())
        stops.push_back(static_cast<std::uint32_t>(nextGrapheme(model, stops.back())));
    for (std::uint32_t x = 0; x <= model.size(); ++x) {
        REQUIRE(map.toDisplay(x) == walk.places[x]);
        REQUIRE((x == 0 || map.toDisplay(x - 1) <= map.toDisplay(x)));
    }
    for (std::uint32_t d = 0; d <= walk.text.size(); ++d) {
        std::vector<std::uint32_t> here;
        std::uint32_t before = 0, after = stops.back();
        for (const std::uint32_t stop : stops) {
            if (walk.places[stop] == d)
                here.push_back(stop);
            if (walk.places[stop] < d)
                before = stop;
        }
        for (auto stop = stops.rbegin(); stop != stops.rend(); ++stop)
            if (walk.places[*stop] > d)
                after = *stop;
        INFO("display offset " << d);
        REQUIRE(map.toModel(d, Side::Before) == (here.empty() ? before : here.front()));
        REQUIRE(map.toModel(d, Side::After) == (here.empty() ? after : here.back()));
    }
    // The round trip: every stop is between the two answers, and equal to one if nothing is hidden there.
    for (std::size_t i = 0; i < stops.size(); ++i) {
        const std::uint32_t place = map.toDisplay(stops[i]);
        if (i == 0 || walk.places[stops[i - 1]] < place)
            REQUIRE(map.toModel(place, Side::Before) == stops[i]);
        if (i + 1 == stops.size() || walk.places[stops[i + 1]] > place)
            REQUIRE(map.toModel(place, Side::After) == stops[i]);
    }
}

void checkSpans(const InlineContent& content) {
    REQUIRE(content.spans.size() == content.looks.size());
    std::uint32_t at = 0;
    for (std::size_t i = 0; i < content.spans.size(); ++i) {
        const StyledSpan& span = content.spans[i];
        REQUIRE(span.begin == at);
        REQUIRE(span.end > at);
        at = span.end;
        if (i == 0)
            continue;
        const StyledSpan& last = content.spans[i - 1];
        REQUIRE_FALSE((content.looks[i] == content.looks[i - 1] && span.font == last.font &&
                       span.letterSpacing == last.letterSpacing && span.language == last.language));
    }
    REQUIRE(at == content.text.size());
}

void checkItems(const InlineContent& content) {
    std::size_t item = 0;
    for (std::size_t at = 0; at < content.text.size(); ++at) {
        const char16_t c = content.text[at];
        if (c != u'\t' && c != u'\n' && c != objectCharacter)
            continue;
        REQUIRE(item < content.items.size());
        const InlineItem& found = content.items[item++];
        REQUIRE(found.offset == at);
        REQUIRE((found.kind == InlineItem::Kind::Tab) == (c == u'\t'));
        REQUIRE((found.kind == InlineItem::Kind::LineBreak) == (c == u'\n'));
    }
    REQUIRE(item == content.items.size());
}

} // namespace

TEST_CASE("the display text of random documents agrees with a plain walk") {
    std::size_t hidden = 0, fields = 0;
    InlineContentCache cache;
    for (std::uint32_t seed = 1; seed <= 150; ++seed) {
        std::mt19937 random(seed);
        Document document = property::startDocument(seed);
        const Document start = document;
        for (const Ref<Story>& story : start.stories->all()) {
            Story copy = *story;
            for (const auto& [id, paragraph] : paragraphsOf(start))
                copy.blocks = withParagraph(copy.blocks, id,
                                            [&random](Paragraph& changed) { hideSome(changed, random); });
            document = withStory(document, std::move(copy));
        }
        DerivedData derived = computeDerivedData(document);
        StyleResolver resolver;
        for (const auto& [id, paragraph] : paragraphsOf(document)) {
            for (std::uint32_t at = 0; at < paragraph->text.size(); ++at)
                if (random() % 8 == 0)
                    derived.pageValues[{id, at}] = {std::u16string(random() % 4, u'9'), random() % 4 == 0};
            for (const RevisionView view : {RevisionView::AllMarkup, RevisionView::Final}) {
                INFO("seed " << seed << " paragraph " << id.value << " view " << static_cast<int>(view));
                const Walk walk(document, *paragraph, derived, view);
                const Ref<InlineContent> content = cache.get(document, paragraph, derived, view, resolver);
                REQUIRE(content->text == walk.text);
                checkMap(content->map, paragraph->text, walk);
                checkSpans(*content);
                checkItems(*content);
                fields += content->fields.size();
                hidden += walk.text.size() < paragraph->text.size() ? 1 : 0;
            }
        }
    }
    CHECK(hidden > 100);
    CHECK(fields > 100);
}
