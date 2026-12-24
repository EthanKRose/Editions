#include "layout/page_builder.h"

#include "property/generator.h"
#include "property/start_document.h"
#include "support/fake_shaper.h"
#include "support/pages.h"
#include "support/random_tables.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <random>
#include <variant>
#include <vector>

// The oracle: after each random edit, undo and redo, pages made from those of an earlier version are those
// that layout from nothing gives. The commands and their choices come from tests/property.

using namespace de;
using namespace de::test;

namespace {

class Oracle {
public:
    explicit Oracle(std::uint32_t seed) : random_(seed) {}

    // Lays out the next version from each state that is left from the ones before.
    void check(const Document& document) {
        const DerivedData derived = computeDerivedData(document, complete_.derived);
        const LayoutState full = layoutAll(document, derived, shaper_);
        for (const LayoutState& part : parts_) // the second edit comes before the job for the first one ends
            finish(part, document, derived, full);

        // Every 16th time, the job is given up behind each page, or each nth one of a long document, else
        // after a random step.
        constexpr std::size_t most = 32;
        const bool isThorough = random_() % 16 == 0;
        const std::size_t nth = full.pages.size() / most + 1, first = random_() % nth;
        const std::size_t stop = random_() % (full.leaves->all.size() + 1);
        std::vector<LayoutState> parts;
        LayoutJob job(complete_, document, derived, cache_);
        for (std::size_t steps = 0;; ++steps) {
            const std::size_t count = job.state().pages.size();
            if (steps == stop || (isThorough && count % nth == first &&
                                  (parts.empty() || parts.back().pages.size() != count))) {
                isRight = isRight && count <= full.pages.size() &&
                          std::equal(job.state().pages.begin(), job.state().pages.end(), full.pages.begin(),
                                     isEqual<PageLayout>);
                parts.push_back(job.state()); // the same after all steps between two pages
            }
            if (!job.step())
                break;
        }
        isRight =
            isRight && job.state().isComplete() && job.state() == full && job.state().reach == full.reach;
        complete_ = job.state();
        parts_ = std::move(parts);
    }

    bool isRight = true;

private:
    void finish(const LayoutState& base, const Document& document, const DerivedData& derived,
                const LayoutState& full) {
        LayoutJob job(base, document, derived, cache_);
        while (job.step()) {
        }
        isRight = isRight && job.state() == full && job.state().reach == full.reach;
    }

    std::mt19937 random_;
    FakeShaper shaper_;
    FlowCache cache_{shaper_};
    LayoutState complete_;
    std::vector<LayoutState> parts_;
};

// Gives the tables of the body a style in which the text of a row depends on its place. Not a part of the
// document that is edited: a command could take the style for one of paragraphs.
class TableStyler {
public:
    TableStyler() {
        style_.id = "Rows";
        style_.kind = StyleKind::Table;
        for (const TablePart part : {TablePart::LastRow, TablePart::EvenRows, TablePart::LastColumn}) {
            TablePartStyle each;
            each.part = part;
            each.run = ref(only(&RunProps::size, pt(part == TablePart::LastRow ? 24 : 16)));
            style_.parts.push_back(each);
        }
    }

    Document styled(Document document) {
        if (from_ != document.styles) { // the same sheet again gives the same object, as layout compares them
            from_ = document.styles;
            StyleSheet sheet = *from_;
            sheet.styles.push_back(ref(style_));
            to_ = ref(sheet);
        }
        document.styles = to_;
        BlockList list = body(document);
        for (std::size_t i = 0; i < list.size(); ++i) {
            const Block child = list.at(i);
            if (const auto* table = std::get_if<Ref<Table>>(&child)) {
                Table copy = **table;
                Ref<TableProps>& styled = props_[copy.props]; // the same for the same ones, as for the sheet
                if (!styled) {
                    TableProps props = *copy.props;
                    props.style = "Rows";
                    props.look = TableLook{false, true, false, true, true, false};
                    styled = ref(props);
                }
                copy.props = styled;
                list = list.replace(i, ref(copy));
            }
        }
        return withBody(document, list);
    }

private:
    Style style_;
    std::map<Ref<TableProps>, Ref<TableProps>> props_; // with the style, by those without
    Ref<StyleSheet> from_, to_;
};

// The document with a change that no command of the generator makes: of a list, a style, the tab stops, a
// section, the rows of a table, or of what paragraphs show.
Document varied(Document document, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    const std::size_t kind = pick(11);
    if (kind > 9)
        return withChangedTable(document, random);
    if (kind > 4) {
        // One paragraph, or all but a few.
        const Paragraphs all = paragraphsOf(document); // those of other stories change nothing
        const std::size_t one = pick(all.size());
        const bool isMost = pick(4) == 0;
        BlockList list = body(document);
        std::size_t index = 0;
        for (const auto& [id, paragraph] : all)
            if ((index++ == one) != isMost)
                list = withParagraph(list, id, [&](Paragraph& each) {
                    if (kind == 5) {
                        each = hidden(each);
                        return;
                    }
                    if (kind == 6) {
                        each = withRuns(each, [&](RunProps& look) { relook(look, random); });
                        return;
                    }
                    ParagraphProps props = *each.props;
                    redress(props, random);
                    each.props = ref(props);
                });
        return withBody(document, list);
    }
    if (kind == 0 && !document.numbering->abstracts.empty()) {
        Numbering numbering = *document.numbering;
        std::vector<NumberingLevel>& levels = numbering.abstracts[pick(numbering.abstracts.size())].levels;
        if (!levels.empty()) {
            NumberingLevel& level = levels[pick(2) == 0 ? 0 : pick(levels.size())];
            const std::size_t change = pick(4);
            if (change == 0)
                level.text += u")))";
            else if (change == 1)
                level.start += 100;
            else if (change == 2)
                level.run = ref(only(&RunProps::size, pt(30)));
            else
                level.paragraph = ref(only(&ParagraphProps::indentStart, pt(20)));
        }
        document.numbering = ref(numbering);
    } else if (kind == 1) {
        StyleSheet sheet = *document.styles;
        Ref<Style>& style = sheet.styles[pick(sheet.styles.size())];
        Style changed = *style;
        changed.run = ref(only(&RunProps::size, pt(14)));
        changed.paragraph = ref(only(&ParagraphProps::spaceBefore, pt(10)));
        style = ref(changed);
        document.styles = ref(sheet);
    } else if (kind == 2) {
        DocSettings settings = *document.settings;
        settings.defaultTabStop = pt(13);
        document.settings = ref(settings);
    } else if (kind == 3) {
        document.finalSection = ref(section(60, 60));
    } else {
        BlockList list = body(document);
        for (std::size_t i = 0; i < list.size(); ++i)
            if (const auto* table = std::get_if<Ref<Table>>(&list.at(i));
                table && (*table)->rows.size() > 1) {
                Table copy = **table;
                copy.rows.erase(copy.rows.begin() + (pick(2) == 0 ? 0 : 1));
                list = list.replace(i, ref(copy));
            }
        document = withBody(document, list);
    }
    return document;
}

// Shows `check` a random document after each of its random edits, some with a change of another kind.
template <class Check> void editAtRandom(std::uint32_t seed, const Check& check) {
    std::mt19937 random(seed);
    const Document start =
        withTableLooks(withLayout(property::startDocument(seed), random), random, 3, seed % 4 == 0);
    property::RandomEdits edits(seed);
    Editor editor(start, edits.clock(), edits.wallClock());
    TableStyler tables;
    check(tables.styled(start));
    const Subscription observer = editor.onChange([&](const Change& change) {
        check(tables.styled(change.after));
        if (random() % 4 == 0) // and with the next change back again
            check(varied(tables.styled(change.after), random));
    });
    if (const auto failure = edits.run(editor, 60)) {
        std::cerr << failure->report;
        FAIL("the edits themselves failed, see above");
    }
}

// The same for changes of tables. Commands change the text of cells much more often than the looks of rows,
// and so miss what depends on these.
template <class Check> void changeTablesAtRandom(std::uint32_t seed, const Check& check) {
    std::mt19937 random(seed);
    Document document =
        withTableLooks(withLayout(property::startDocument(seed), random), random, seed % 3, true);
    if (seed % 2 == 0)
        document.finalSection = ref(section(100, 60));
    check(document);
    for (std::size_t change = 0; change < 25; ++change) {
        const Document next =
            random() % 4 == 0 ? varied(document, random) : withChangedTable(document, random);
        check(next);
        if (random() % 6 != 0) // else back again
            document = next;
    }
}

// Every 16th seed of the range, from this part on.
template <class Run> void forSeeds(property::SeedRange seeds, std::uint32_t part, const Run& run) {
    for (std::uint64_t seed = std::uint64_t{seeds.first} + part; seed <= seeds.second; seed += 16) {
        INFO("seed " << seed);
        Oracle oracle(static_cast<std::uint32_t>(seed));
        std::size_t versions = 0;
        run(static_cast<std::uint32_t>(seed), [&](const Document& document) {
            if (!oracle.isRight)
                return;
            oracle.check(document);
            ++versions;
        });
        INFO("the last of " << versions << " versions");
        REQUIRE(oracle.isRight);
    }
}

// Which share of the pages of a version is from the one before, without layout from nothing.
class Reuse {
public:
    void check(const Document& document) {
        LayoutJob job(state_, document, computeDerivedData(document, state_.derived), cache_);
        while (job.step()) {
        }
        const auto same = std::ranges::count_if(job.state().pages, [this](const Ref<PageLayout>& page) {
            return std::ranges::find(state_.pages, page) != state_.pages.end();
        });
        shares += static_cast<double>(same) / static_cast<double>(job.state().pages.size());
        ++layouts;
        state_ = job.state();
    }

    std::size_t layouts = 0;
    double shares = 0;

private:
    FakeShaper shaper_;
    FlowCache cache_{shaper_};
    LayoutState state_;
};

} // namespace

// Many parts, so that none takes long with a sanitizer. DE_PROPERTY_SEEDS works here as in
// tests/property/undo_test.cpp.
TEMPLATE_TEST_CASE_SIG("incremental layout equals full layout after random edits", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15) {
    forSeeds(property::chosenSeeds({1, 64}), part,
             [](std::uint32_t seed, const auto& check) { editAtRandom(seed, check); });
}

TEMPLATE_TEST_CASE_SIG("incremental layout equals full layout after random changes of tables", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15) {
    forSeeds(property::chosenSeeds({1, 160}), part,
             [](std::uint32_t seed, const auto& check) { changeTablesAtRandom(seed, check); });
}

TEST_CASE("most pages of random documents are taken from the version before") {
    // By document: in one with very narrow columns, a single row can be 200 pages long, and is laid out
    // whole. The documents are small, and many edits reach far.
    double edits = 0, tables = 0;
    for (std::uint32_t seed = 1; seed <= 48; ++seed) {
        Reuse edited, changed;
        editAtRandom(seed, [&edited](const Document& document) { edited.check(document); });
        changeTablesAtRandom(seed, [&changed](const Document& document) { changed.check(document); });
        edits += edited.shares / static_cast<double>(edited.layouts) / 48;
        tables += changed.shares / static_cast<double>(changed.layouts) / 48;
    }
    INFO("reused " << edits << " after edits, " << tables << " after changes of tables");
    CHECK(edits > 0.5);
    CHECK(tables > 0.45);
}
