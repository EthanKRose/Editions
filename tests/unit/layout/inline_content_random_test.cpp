#include "core/text/graphemes.h"
#include "layout/inline_content.h"
#include "layout/inline_content_cache.h"
#include "property/start_document.h"
#include "support/fields.h"
#include "support/notation.h"
#include "support/random_steps.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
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
        : document_(document), paragraph_(paragraph), view_(view) {
        const Units units = unitsOf(paragraph.text, paragraph.runs, paragraph.objects);
        for (std::size_t i = 0; i < units.size(); ++i) {
            places.push_back(static_cast<std::uint32_t>(text.size()));
            const auto* field =
                units[i].character == objectCharacter ? std::get_if<Ref<Field>>(&units[i].object) : nullptr;
            const FieldValue* value = field && isShown(units[i], view)
                                          ? derived.value(paragraph.id, static_cast<std::uint32_t>(i))
                                          : nullptr;
            const std::size_t before = text.size();
            const bool isMissing = value && value->missingTarget;
            if (value && (!isMissing || value->text == u"Missing reference")) {
                SpanLook look = lookOf(units[i], {}, isMissing);
                look.props = lookOfValue(**field, look.props);
                isJoined_ = false;
                for (const char16_t c : value->text)
                    addText(c, look);
                isJoined_ = false;
                continue;
            }
            add(units[i], {}, isMissing);
            const bool isReference = field && (*field)->spec.kind == FieldKind::Ref;
            if ((isMissing || isReference) && isShown(units[i], view) && text.size() == before) {
                isJoined_ = false;
                for (const char16_t c : std::u16string_view(u"Missing reference"))
                    addText(c, lookOf(units[i], {}, true));
                isJoined_ = false;
            }
        }
        places.push_back(static_cast<std::uint32_t>(text.size()));
    }

    std::u16string text;
    std::vector<SpanLook> looks;       // of each unit of the text
    std::vector<std::uint32_t> places; // of each model offset in the text

private:
    using AllMarks = std::vector<Ref<RevisionMarks>>; // around something, the outermost first

    Ref<RunProps> propsOf(const Unit& unit) {
        return resolver_.run(document_, paragraph_.props, unit.attributes.props);
    }

    bool isShown(const Unit& unit, RevisionView view) {
        const Run& run = unit.attributes;
        return !propsOf(unit)->hidden.value_or(false) &&
               !(view == RevisionView::Final && run.marks && run.marks->deleted);
    }

    SpanLook lookOf(const Unit& unit, AllMarks around, bool isMissing) {
        SpanLook look{propsOf(unit), nullptr, isMissing};
        around.push_back(unit.attributes.marks);
        RevisionMarks all;
        for (auto marks = around.rbegin(); marks != around.rend(); ++marks) { // the outermost wins
            if (!*marks)
                continue;
            all.inserted = (*marks)->inserted ? (*marks)->inserted : all.inserted;
            all.deleted = (*marks)->deleted ? (*marks)->deleted : all.deleted;
            all.formatted = (*marks)->formatted ? (*marks)->formatted : all.formatted;
        }
        if (view_ == RevisionView::AllMarkup && (all.inserted || all.deleted || all.formatted))
            look.marks = ref(std::move(all));
        return look;
    }

    // Of the first unit of the saved result that is neither hidden nor deleted.
    Ref<RunProps> lookOfValue(const Field& field, const Ref<RunProps>& own) {
        for (const Unit& unit : unitsOf(field.cached.text, field.cached.runs, field.cached.objects))
            if (isShown(unit, RevisionView::Final))
                return propsOf(unit);
        return own;
    }

    // In capitals, if the look asks for it. A mark is as small as the letter before it in the same run.
    void addText(char16_t c, SpanLook look) {
        const RunProps& props = *look.props;
        const bool isLarge = props.caps.value_or(false);
        const bool isSmall = props.smallCaps.value_or(false) && !isLarge;
        const std::u16string shown = isLarge || isSmall ? upperCase({&c, 1}).text : std::u16string(1, c);
        const bool isMark = (c >= 0x300 && c < 0x370) || (c >= 0x591 && c < 0x5BE) || c == 0x200D;
        look.isSmall = isSmall && (isMark && isJoined_ ? looks.back().isSmall : shown[0] != c);
        text += shown;
        looks.resize(text.size(), look);
        isJoined_ = true;
    }

    void add(const Unit& unit, AllMarks around, bool isMissing) {
        isJoined_ = isJoined_ && last_ && sameAttributes(*last_, unit.attributes);
        last_ = unit.attributes;
        if (unit.character == objectCharacter)
            isJoined_ = false;
        if (!isShown(unit, view_))
            return;
        const auto* field = std::get_if<Ref<Field>>(&unit.object);
        const auto* opaque = std::get_if<Ref<OpaqueInline>>(&unit.object);
        if (unit.character == objectCharacter && field) {
            around.push_back(unit.attributes.marks);
            const InlineSlice& saved = (*field)->cached;
            for (const Unit& inner : unitsOf(saved.text, saved.runs, saved.objects))
                add(inner, around, isMissing);
            isJoined_ = false;
        } else if (unit.character != objectCharacter) {
            addText(unit.character, lookOf(unit, around, isMissing));
        } else if (!opaque || (*opaque)->role == MarkerRole::None) {
            text += unit.character;
            looks.push_back(lookOf(unit, around, isMissing));
        }
    }

    const Document& document_;
    const Paragraph& paragraph_;
    RevisionView view_;
    StyleResolver resolver_;
    std::optional<Run> last_; // of the last unit
    bool isJoined_ = false;   // the next unit goes on in the text of the last one
};

// With a character style and a paragraph style that hide text; in both at once it shows (SPEC 4.4).
Document withHidingStyles(Document document) {
    StyleSheet sheet = *document.styles;
    for (const StyleKind kind : {StyleKind::Character, StyleKind::Paragraph}) {
        Style style;
        style.id = kind == StyleKind::Character ? "Secret" : "Dark";
        style.kind = kind;
        style.run = ref(only(&RunProps::hidden, true));
        sheet.styles.push_back(ref(std::move(style)));
    }
    document.styles = ref(std::move(sheet));
    return document;
}

// Puts into a paragraph what start documents do not have: hidden text, clusters of which a part is hidden,
// and fields in fields.
void hideSome(Paragraph& paragraph, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    Units units = unitsOf(paragraph.text, paragraph.runs, paragraph.objects);
    for (std::size_t count = pick(4); count > 0; --count) {
        std::vector<Piece> pieces;
        for (std::size_t left = 1 + pick(5); left > 0; --left) {
            static const std::vector<std::u16string> texts{u"\u0301", u"\u200D",  u"\U0001F469",
                                                           u"x",      u"\u05B0",  u"\t",
                                                           u"\u00DF", u"X\uFB03", u"\u0390"};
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
            else if (pick(2) == 0)
                piece.run.props = ref(only(pick(3) == 0 ? &RunProps::caps : &RunProps::smallCaps, true));
            else if (pick(3) == 0)
                piece.run.props = ref(bold());
            if (pick(6) == 0)
                piece = deleted(piece);
            else if (pick(4) == 0)
                piece.run.marks = notation::insertedByAnn();
            pieces.push_back(std::move(piece));
        }
        const InlineSlice added = slice(pieces);
        const Units fresh = unitsOf(added.text, added.runs, added.objects);
        std::size_t at = pick(units.size() + 1);
        if (at < units.size() && units[at].character >= 0xDC00 && units[at].character <= 0xDFFF)
            --at;
        units.insert(units.begin() + signedOf(at), fresh.begin(), fresh.end());
    }
    for (Unit& unit : units)
        if (pick(20) == 0 && (unit.character < 0xD800 || unit.character > 0xDFFF))
            unit.attributes.props = ref(only(&RunProps::style, "Secret"));
    setContent(paragraph, units);
    if (pick(5) == 0)
        paragraph.props = ref(only(&ParagraphProps::style, "Dark"));
}

// What a Ref to a part of a paragraph must show, worked out from the paragraph alone.
struct Expected {
    std::u16string text; // of the reference
    Position place;
};

// Adds a bookmark over a random part of a random paragraph, and a Ref to it at the end of another one, whose
// saved result is "saved" or empty. The part has no field with a value of its own.
Expected addReference(Document& document, std::uint32_t number, std::mt19937& random) {
    std::set<BlockId> gone; // in rows and cells that are marked as deleted
    for (const Ref<Story>& story : document.stories->all())
        eachNode(story->blocks, [&gone]([[maybe_unused]] const auto& node) {
            if constexpr (requires { node->cells; } || requires { node->shells; })
                if (node->marks && node->marks->deleted) {
                    Table holder;
                    if constexpr (requires { node->cells; })
                        holder.rows = {node};
                    else
                        holder.rows = {ref(row(*node))};
                    eachNode(blocks(holder), [&gone](const auto& inner) { gone.insert(inner->id); });
                }
        });
    const Paragraphs all = paragraphsOf(document);
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    const Ref<Paragraph> source = std::next(all.begin(), signedOf(pick(all.size())))->second;
    BlockId target = source->id; // deleted fields get no value
    do
        target = std::next(all.begin(), signedOf(pick(all.size())))->first;
    while (gone.contains(target));
    const std::u16string name = u"own" + std::u16string(1, static_cast<char16_t>(u'0' + number));

    const Units units = unitsOf(source->text, source->runs, source->objects);
    const auto isInPair = [&units](std::size_t at) {
        return at < units.size() && units[at].character >= 0xDC00 && units[at].character <= 0xDFFF;
    };
    std::size_t from = pick(units.size() + 1);
    from -= isInPair(from) ? 1 : 0;
    std::size_t to = from;
    std::u16string text;
    bool isAnySeen = false, isAnyHidden = false;
    StyleResolver resolver;
    // Only text and what is in fields without a value; no objects, whatever they are.
    const std::function<void(const Unit&)> add = [&](const Unit& unit) {
        const Run& run = unit.attributes;
        const bool isHidden = *resolver.run(document, source->props, run.props)->hidden;
        isAnyHidden = isAnyHidden || isHidden;
        if (isHidden || gone.contains(source->id) || (run.marks && run.marks->deleted))
            return;
        isAnySeen = true;
        const auto* field = std::get_if<Ref<Field>>(&unit.object);
        if (unit.character != objectCharacter) {
            text += unit.character;
        } else if (field) {
            const InlineSlice& saved = (*field)->cached;
            for (const Unit& inner : unitsOf(saved.text, saved.runs, saved.objects))
                add(inner);
        }
    };
    for (const std::size_t end = from + pick(units.size() - from + 1); to < end || isInPair(to); ++to) {
        const auto* field = std::get_if<Ref<Field>>(&units[to].object);
        if (field && units[to].character == objectCharacter &&
            ((*field)->spec.kind == FieldKind::Seq || (*field)->spec.kind == FieldKind::Ref))
            break;
        add(units[to]);
    }

    const bool isEmpty = pick(2) == 0;
    const RunProps open = only(&RunProps::hidden, false); // whatever the style of the paragraph says
    Field reference;
    reference.spec = {FieldKind::Ref, u"REF " + name, name, false};
    reference.cached = slice({r(isEmpty ? u"" : u"saved", open)});
    const Document before = document;
    for (const Ref<Story>& story : before.stories->all()) {
        Story copy = *story;
        copy.blocks = withParagraph(copy.blocks, target, [&reference, &open](Paragraph& paragraph) {
            Units changed = unitsOf(paragraph.text, paragraph.runs, paragraph.objects);
            Piece piece = obj(reference);
            piece.run.props = ref(open);
            const InlineSlice added = slice({piece});
            const Units fresh = unitsOf(added.text, added.runs, added.objects);
            changed.insert(changed.end(), fresh.begin(), fresh.end());
            setContent(paragraph, changed);
        });
        document = withStory(document, std::move(copy));
    }
    const AnchorId id{5'000'000 + number};
    const Position start{source->id, static_cast<std::uint32_t>(from)};
    const Position end{source->id, static_cast<std::uint32_t>(to)};
    REQUIRE(applyStep(document, SetAnchor{id, AnchorRecord{{id, AnchorKind::Bookmark, start, end},
                                                           ref(AnchorPayload{name, {}, {}})}}));
    while (!text.empty() && text.back() == u'\n') // as at the end of a paragraph
        text.pop_back();
    if (text.empty())
        text = isEmpty || (isAnyHidden && !isAnySeen) ? u"Missing reference" : u"saved";
    return {text, {target, static_cast<std::uint32_t>(all.at(target)->text.size())}};
}

// Every rule of OffsetMap, by trying all offsets.
void checkMap(const OffsetMap& map, const std::u16string& model, const Walk& walk) {
    std::vector<std::uint32_t> stops{0};
    while (stops.back() < model.size())
        stops.push_back(stops.back() + static_cast<std::uint32_t>(
                                           nextGrapheme(std::u16string_view(model).substr(stops.back()), 0)));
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

void checkSpans(const InlineContent& content, const Walk& walk) {
    REQUIRE(content.spans.size() == content.looks.size());
    std::uint32_t at = 0;
    for (std::size_t i = 0; i < content.spans.size(); ++i) {
        const StyledSpan& span = content.spans[i];
        REQUIRE(span.begin == at);
        REQUIRE(span.end > at);
        for (; at < span.end; ++at)
            REQUIRE(content.looks[i] == walk.looks[at]);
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
    std::size_t hidden = 0, fields = 0, small = 0;
    std::array<std::size_t, 3> kinds{}; // what the Refs show: saved text, that they are missing, or a value
    InlineContentCache cache;
    for (std::uint32_t seed = 1; seed <= 150; ++seed) {
        std::mt19937 random(seed);
        Document document = withHidingStyles(property::startDocument(seed));
        const Document start = document;
        for (const Ref<Story>& story : start.stories->all()) {
            Story copy = *story;
            for (const auto& [id, paragraph] : paragraphsOf(start))
                copy.blocks = withParagraph(copy.blocks, id,
                                            [&random](Paragraph& changed) { hideSome(changed, random); });
            document = withStory(document, std::move(copy));
        }
        std::vector<Expected> references;
        references.reserve(4);
        for (std::uint32_t number = 0; number < 4; ++number)
            references.push_back(addReference(document, number, random));
        DerivedData derived = computeDerivedData(document);
        for (const Expected& expected : references) {
            StyleResolver styles;
            const InlineContent content =
                inlineContent(document, *paragraphsOf(document).at(expected.place.block), derived,
                              RevisionView::AllMarkup, styles);
            const auto field = std::ranges::find(content.fields, expected.place.offset, &InlineField::model);
            INFO("seed " << seed << " reference in " << expected.place.block.value);
            REQUIRE(field != content.fields.end());
            REQUIRE(content.text.substr(field->begin, field->end - field->begin) == expected.text);
            ++kinds[expected.text == u"saved" ? 0 : expected.text == u"Missing reference" ? 1 : 2];
        }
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
                checkSpans(*content, walk);
                checkItems(*content);
                fields += content->fields.size();
                small += std::ranges::any_of(content->looks, &SpanLook::isSmall) ? 1 : 0;
                hidden += walk.text.size() < paragraph->text.size() ? 1 : 0;
            }
        }
    }
    CHECK(hidden > 100);
    CHECK(small > 100);
    CHECK(fields > 100);
    CHECK(kinds[0] > 20);
    CHECK(kinds[1] > 20);
    CHECK(kinds[2] > 100);
}
