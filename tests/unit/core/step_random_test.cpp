#include "core/edit/step.h"

#include "core/model/validate.h"
#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// One UTF-16 unit with all that belongs to it. The tag follows it through all steps.
struct Unit {
    char16_t character = 0;
    Run attributes = {}; // its `end` is not used
    InlineObject object = Ref<Break>();
    std::uint64_t tag = 0;
};
using Units = std::vector<Unit>;
using Shadow = std::map<BlockId, Units>;
using Places = std::map<std::uint64_t, Position>; // by tag

std::ptrdiff_t signedOf(std::size_t value) { return static_cast<std::ptrdiff_t>(value); }

Units unitsOf(const std::u16string& text, const std::vector<Run>& runs,
              const std::vector<InlineObject>& objects) {
    Units result;
    std::size_t run = 0;
    std::size_t object = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        while (runs.at(run).end <= i)
            ++run;
        Unit unit;
        unit.character = text[i];
        unit.attributes = runs[run];
        if (text[i] == objectCharacter)
            unit.object = objects.at(object++);
        result.push_back(std::move(unit));
    }
    return result;
}

bool sameUnits(const Units& a, const Units& b) {
    return std::ranges::equal(a, b, [](const Unit& x, const Unit& y) {
        return x.character == y.character && sameAttributes(x.attributes, y.attributes) &&
               x.object == y.object;
    });
}

Places placesOf(const Shadow& shadow) {
    Places result;
    for (const auto& [block, units] : shadow)
        for (std::size_t i = 0; i < units.size(); ++i)
            result[units[i].tag] = {block, static_cast<std::uint32_t>(i)};
    return result;
}

// Every unit that exists on both sides must be where the mapping says, by its left and by its right edge.
void checkSurvivors(const Places& before, const Places& after, const Mapping& mapping) {
    for (const auto& [tag, old] : before) {
        const auto now = after.find(tag);
        if (now == after.end())
            continue;
        const Position right{old.block, old.offset + 1};
        const Position newRight{now->second.block, now->second.offset + 1};
        INFO("unit at block " << old.block.value << ", offset " << old.offset);
        REQUIRE(mapping.map(old, Gravity::After) == Mapped{now->second, false});
        REQUIRE(mapping.map(right, Gravity::Before) == Mapped{newRight, false});
    }
}

// A position is deleted exactly if the units on both sides of it are gone.
void checkDeleted(const Shadow& before, const Places& after, const Mapping& mapping) {
    for (const auto& [block, units] : before) {
        for (std::size_t i = 0; i <= units.size(); ++i) {
            const bool inside = i > 0 && i < units.size() && !after.contains(units[i - 1].tag) &&
                                !after.contains(units[i].tag);
            INFO("block " << block.value << ", offset " << i);
            const Position position{block, static_cast<std::uint32_t>(i)};
            REQUIRE(mapping.map(position, Gravity::Before).deleted == inside);
            REQUIRE(mapping.map(position, Gravity::After).deleted == inside);
        }
    }
}

// Makes random valid steps, and does the same to a plain model of the text, unit by unit.
class RandomSteps {
public:
    RandomSteps(std::uint32_t seed, const Document& document) : random_(seed) {
        for (const auto& [id, node] : paragraphsOf(document)) {
            shadow[id] = tagged(unitsOf(node->text, node->runs, node->objects));
            nextId_ = std::max(nextId_, id.value + 1000);
        }
    }

    Step next(const Document& document) {
        const Paragraphs all = paragraphsOf(document);
        const Ref<Paragraph> target = std::next(all.begin(), signedOf(pick(all.size())))->second;
        touched = {target->id};
        switch (pick(6)) {
        case 0:
            return setRuns(*target);
        case 1:
            return replaceObject(all);
        case 2:
            return split(*target);
        case 3:
            return join(document);
        default:
            return replaceText(*target);
        }
    }

    Shadow shadow;             // the document as it must be after the last step made
    std::set<BlockId> touched; // by the last step

private:
    std::size_t pick(std::size_t count) { return static_cast<std::size_t>(random_() % count); }

    Units tagged(Units units) {
        for (Unit& unit : units)
            unit.tag = nextTag_++;
        return units;
    }

    // New pointers each time for equal properties and marks, but only two links and few actions.
    Run attributes() {
        Run run;
        run.props = ref(pick(2) == 0 ? bold() : RunProps{});
        if (pick(4) == 0)
            run.marks = ref(RevisionMarks{ChangeMark{info(), {}}, {}, {}});
        if (pick(3) == 0)
            run.link = links_.at(pick(links_.size()));
        return run;
    }

    InlineObject object() {
        if (pick(2) == 0)
            return ref(Break{pick(2) == 0 ? BreakKind::Page : BreakKind::Column});
        Image image;
        image.width = static_cast<Emu>(pick(5));
        return ref(image);
    }

    const Ref<RevisionInfo>& info() { return infos_.at(pick(infos_.size())); }

    // The mark of a new paragraph end, often one that shares its action with what follows.
    ParagraphMark newMark() {
        ParagraphMark mark;
        if (pick(3) > 0)
            mark.marks = ref(RevisionMarks{ChangeMark{info(), {}}, {}, {}});
        return mark;
    }

    ParagraphAttrs attrs(const ParagraphMark& mark) {
        ParagraphAttrs result;
        result.props = ref(only(&ParagraphProps::numbering, NumId{0}));
        if (pick(2) == 0)
            result.propsChange = ref(PropsChange<ParagraphProps>{info(), ref(ParagraphProps{})});
        result.mark = mark;
        return result;
    }

    // An offset that is not inside a surrogate pair.
    std::uint32_t offsetIn(const std::u16string& text) {
        const std::size_t offset = pick(text.size() + 1);
        const bool low = offset < text.size() && text[offset] >= 0xDC00 && text[offset] <= 0xDFFF;
        return static_cast<std::uint32_t>(offset - (low ? 1 : 0));
    }
    std::pair<std::uint32_t, std::uint32_t> rangeIn(const std::u16string& text) {
        const std::uint32_t a = offsetIn(text);
        const std::uint32_t b = offsetIn(text);
        return std::minmax(a, b);
    }

    Step replaceText(const Paragraph& target) {
        touched = {target.id};
        const auto [from, to] = rangeIn(target.text);
        InlineSlice slice;
        for (std::size_t pieces = pick(4); pieces > 0; --pieces) {
            const std::size_t kind = pick(5);
            if (kind == 0) {
                slice.text += objectCharacter;
                slice.objects.push_back(object());
            } else if (kind == 1) {
                slice.text += u"\U0001F469";
            } else {
                slice.text += std::u16string(1 + pick(3), static_cast<char16_t>(u'a' + pick(26)));
            }
            Run run = attributes();
            run.end = static_cast<std::uint32_t>(slice.text.size());
            slice.runs.push_back(run);
        }
        Units& units = shadow[target.id];
        const Units added = tagged(unitsOf(slice.text, slice.runs, slice.objects));
        units.erase(units.begin() + signedOf(from), units.begin() + signedOf(to));
        units.insert(units.begin() + signedOf(from), added.begin(), added.end());
        return ReplaceText{target.id, from, to, slice};
    }

    Step setRuns(const Paragraph& target) {
        const auto [from, to] = rangeIn(target.text);
        SetRuns step{target.id, from, to, {}};
        Units& units = shadow[target.id];
        const std::u16string text = target.text.substr(from, to - from);
        std::uint32_t begin = 0;
        while (begin < text.size()) {
            Run run = attributes();
            run.end = std::max(offsetIn(text), begin);
            if (run.end == begin)
                run.end = static_cast<std::uint32_t>(text.size());
            for (; begin < run.end; ++begin)
                units[from + begin].attributes = run;
            step.runs.push_back(run);
        }
        return step;
    }

    Step replaceObject(const Paragraphs& all) {
        std::vector<Position> places;
        for (const auto& [id, node] : all)
            for (std::size_t i = 0; i < node->text.size(); ++i)
                if (node->text[i] == objectCharacter)
                    places.push_back({id, static_cast<std::uint32_t>(i)});
        if (places.empty())
            return replaceText(*all.begin()->second);
        const Position place = places[pick(places.size())];
        touched = {place.block};
        const InlineObject changed = object();
        shadow[place.block][place.offset].object = changed;
        return ReplaceObject{place.block, place.offset, changed};
    }

    Step split(const Paragraph& target) {
        const std::uint32_t offset = offsetIn(target.text);
        const BlockId newId{nextId_++};
        touched = {target.id, newId};
        Units& first = shadow[target.id];
        shadow[newId] = Units(first.begin() + signedOf(offset), first.end());
        first.resize(offset);
        return SplitParagraph{target.id, offset, attrs(newMark()), attrs(target.mark), newId};
    }

    Step join(const Document& document) {
        std::vector<std::pair<Ref<Paragraph>, Ref<Paragraph>>> pairs;
        for (const Ref<Story>& story : document.stories->all()) {
            withLists(story->blocks, {}, [&pairs](BlockList list, BlockId /*parent*/) {
                Ref<Paragraph> last;
                for (const Block& child : list) {
                    const auto* node = std::get_if<Ref<Paragraph>>(&child);
                    if (node && last)
                        pairs.emplace_back(last, *node);
                    last = node ? *node : nullptr;
                }
                return list;
            });
        }
        if (pairs.empty())
            return split(*paragraphsOf(document).begin()->second);
        const auto [first, second] = pairs[pick(pairs.size())];
        touched = {first->id, second->id};
        Units& units = shadow[first->id];
        const Units moved = shadow[second->id];
        units.insert(units.end(), moved.begin(), moved.end());
        shadow.erase(second->id);
        return JoinParagraphs{first->id, second->id, attrs(second->mark)};
    }

    std::mt19937 random_;
    std::uint64_t nextId_ = 1;
    std::uint64_t nextTag_ = 1;
    std::array<Ref<Link>, 2> links_{ref(Link{u"https://example.org", {}, {}}),
                                    ref(Link{u"https://example.org", {}, {}})};
    // Two are equal, so that a node with the wrong one looks right on its own.
    std::array<Ref<RevisionInfo>, 3> infos_{ref(RevisionInfo{u"Ann", "2026"}),
                                            ref(RevisionInfo{u"Ann", "2026"}),
                                            ref(RevisionInfo{u"Bob", "2026"})};
};

Document start() {
    Piece linked = r(u"link");
    linked.run.link = ref(Link{u"https://example.org", {}, {}});
    Paragraph sectionEnd = p(u"end of a section");
    sectionEnd.mark.sectionBreak = ref(SectionProps{});
    return doc(
        p({r(u"one \U0001F469 "), linked, r(u"two", bold()), obj(Break{})}), p(),
        table(row(cell(p(u"a"), p(u"b")), cell(p(u"before"), table(row(cell(p(u"deep"), p()))), p(u"after"))),
              row(cell(wrapper(p(u"c"), p(u"d"))), cell(p()))),
        contents(p(u"entry"), p(u"entry 2")), wrapper(p({obj(Image{}), r(u"\U0001F469")}), sectionEnd),
        opaque(), p(u"last"), story(StoryKind::Header, p(u"header"), p(u"more")));
}

} // namespace

TEST_CASE("random steps do what a plain model does, map every unit and undo exactly") {
    constexpr std::uint32_t firstSeed = 20261222;
    std::array<int, std::variant_size_v<Step>> made{};
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 25; ++seed) {
        Document document = start();
        REQUIRE(validate(document).empty());
        RandomSteps steps(seed, document);
        const Shadow original = steps.shadow;
        std::vector<Document> versions{document};
        std::vector<Applied> history;
        std::vector<std::set<BlockId>> touchedBy;
        Mapping whole;

        for (int i = 0; i < 60; ++i) {
            const Shadow oldShadow = steps.shadow;
            const Paragraphs old = paragraphsOf(document);
            const Step step = steps.next(document);
            INFO("seed " << seed << ", step " << i << " of kind " << step.index());
            ++made.at(step.index());
            const Result<Applied> applied = applyStep(document, step);
            REQUIRE(applied.ok());
            const std::vector<Violation> violations = validate(document);
            INFO((violations.empty() ? std::string() : violations.front().message));
            REQUIRE(violations.empty());

            const Paragraphs now = paragraphsOf(document);
            REQUIRE(now.size() == steps.shadow.size());
            for (const auto& [id, node] : now) {
                REQUIRE(sameUnits(unitsOf(node->text, node->runs, node->objects), steps.shadow.at(id)));
                if (!steps.touched.contains(id))
                    REQUIRE(node == old.at(id));
            }

            const Mapping& mapping = applied.value().mapping;
            const Places before = placesOf(oldShadow);
            const Places after = placesOf(steps.shadow);
            checkSurvivors(before, after, mapping);
            checkSurvivors(after, before, mapping.inverted());
            checkDeleted(oldShadow, after, mapping);
            checkDeleted(steps.shadow, before, mapping.inverted());

            whole.append(mapping);
            history.push_back(applied.value());
            touchedBy.push_back(steps.touched);
            versions.push_back(document);
        }
        INFO("seed " << seed);
        checkSurvivors(placesOf(original), placesOf(steps.shadow), whole);
        checkSurvivors(placesOf(steps.shadow), placesOf(original), whole.inverted());

        for (std::size_t i = history.size(); i-- > 0;) {
            INFO("undo of step " << i << " of kind " << history[i].step.index());
            REQUIRE(applyStep(document, history[i].inverse).ok());
            REQUIRE(document == versions[i]);
            if (std::holds_alternative<SplitParagraph>(history[i].step) ||
                std::holds_alternative<JoinParagraphs>(history[i].step)) {
                const Paragraphs restored = paragraphsOf(document);
                for (const auto& [id, node] : paragraphsOf(versions[i]))
                    if (touchedBy[i].contains(id))
                        REQUIRE(restored.at(id) == node);
            }
        }
        for (std::size_t i = 0; i < history.size(); ++i) {
            INFO("redo of step " << i << " of kind " << history[i].step.index());
            REQUIRE(applyStep(document, history[i].step).ok());
            REQUIRE(document == versions[i + 1]);
        }
    }
    for (const int count : made)
        CHECK(count >= 100);
}
