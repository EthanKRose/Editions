#pragma once

#include "layout/notes.h"
#include "support/columns.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

// Documents with footnotes, on the pages of support/columns.h.
namespace de::test {

// A reference to the note with this number: its story is 100 times that, and so is its first block. The
// number in front of its text looks like the text, so that all lines are 10 points high.
inline Piece noteRef(std::uint64_t note, bool isCustom = false) {
    return obj(NoteRef{{note * 100}, isCustom});
}

inline Document withNote(const Document& document, std::uint64_t note, const BlockList& text,
                         bool hasNumber = true) {
    std::vector<Block> numbered;
    for (std::size_t i = 0; i < text.size(); ++i) {
        Block each = text.at(i);
        if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&each)) {
            Paragraph copy = **paragraph;
            copy.id = {note * 100 + i};
            each = ref(std::move(copy));
        }
        numbered.push_back(std::move(each));
    }
    return withStory(
        document,
        Story{{note * 100}, StoryKind::Footnote, BlockList(numbered), {}, ref(RunProps()), hasNumber});
}
// With this many lines: "A1", "A2" for the first one, "B1" for the second.
inline Document withNotes(Document document, const std::vector<int>& lines) {
    for (std::size_t i = 0; i < lines.size(); ++i)
        document = withNote(document, i + 1, blocks(named(static_cast<char>('A' + i), lines[i])));
    return document;
}

namespace shown {

inline std::string note(const PageLayout& page, const PlacedNote& note) {
    std::string result = note.isBegun ? ".." : "";
    for (std::uint32_t i = 0; i < note.items; ++i)
        for (const PlacedLine& line : page.items[note.firstItem + i].fragment->lines) {
            for (const LinePart& part : line.line->parts)
                if (part.kind == LinePart::Kind::Label) {
                    for (const char16_t c : part.shown)
                        result += static_cast<char>(c);
                    result += ':';
                }
            result += textOf(page.items[note.firstItem + i], line) + " ";
        }
    if (result.ends_with(' ')) // a part can be without lines
        result.pop_back();
    return result + (note.goesOn ? ".." : "");
}

// "a1 a2 | b1 ~ 1:A1 A2, 2:B1..": the body as columns() has it, and its notes in their order. Dots stand for
// what is somewhere else.
inline std::string withNotes(const PageLayout& page) {
    std::string result = columns(page);
    for (std::size_t i = 0; i < page.notes.size(); ++i)
        result += (i == 0 ? " ~ " : ", ") + note(page, page.notes[i]);
    return result;
}

} // namespace shown

inline Texts notesIn(const LayoutState& state) {
    Texts result;
    result.reserve(state.pages.size());
    for (const Ref<PageLayout>& page : state.pages)
        result.push_back(shown::withNotes(*page));
    return result;
}
inline Texts notesIn(const Document& document) { return notesIn(laidOut(document)); }

// ---- The rules ----

// What is wrong with the notes of these pages, or nothing: each is there once, whole, in the order of the
// references, beside its reference if that is not the first thing in its column, and over no text. What is
// left of a note, or a whole one, comes first in the next column, before any text.
class NotesCheck {
public:
    explicit NotesCheck(const LayoutState& state) : state_(state) {}

    std::string problem() {
        for (std::size_t page = 0; page < state_.pages.size(); ++page)
            collect(page);
        std::size_t part = 0;
        for (const Use& use : uses_) {
            const std::string where = " of page " + std::to_string(use.page);
            if (part == parts_.size())
                return "a note is missing" + where;
            const Part& first = parts_[part];
            if (first.note->isBegun || first.note->story != use.story)
                return "a note is out of order" + where;
            if (first.page < use.page || (first.page == use.page && first.note->inColumn < use.column))
                return "a note is before its reference" + where;
            if ((first.page != use.page || first.note->inColumn != use.column) && !use.isFirst)
                return "a note is not beside its reference" + where;
            if (isPutOff({use.page, use.column}, first))
                return "a note does not begin in the next column" + where;
            std::vector<Part> all{first};
            while (parts_[part].note->goesOn) {
                ++part;
                if (part == parts_.size() || !parts_[part].note->isBegun ||
                    parts_[part].note->story != use.story)
                    return "a note does not go on" + where;
                if (isPutOff({all.back().page, all.back().note->inColumn}, parts_[part]))
                    return "a note does not go on in the next column" + where;
                all.push_back(parts_[part]);
            }
            ++part;
            if (!isWhole(use.story, all))
                return "a note is not whole" + where;
        }
        if (part != parts_.size())
            return "a note is there twice";
        for (std::size_t page = 0; page < state_.pages.size(); ++page)
            if (isOverText(*state_.pages[page]))
                return "notes and text are over each other on page " + std::to_string(page);
        return {};
    }

private:
    struct Use {
        std::size_t page = 0;
        std::uint32_t column = 0;
        StoryId story;
        bool isFirst = false; // in the first line or row of its column
    };
    struct Part {
        std::size_t page = 0;
        const PlacedNote* note = nullptr;
    };

    // Whether a column between has room or text, but no notes. Those of a section below another one can be
    // too low.
    bool isPutOff(std::pair<std::size_t, std::uint32_t> from, const Part& to) const {
        for (std::size_t page = from.first; page <= to.page; ++page) {
            const PageLayout& layout = *state_.pages[page];
            const std::uint32_t begin = page == from.first ? from.second + 1 : 0;
            const auto end =
                page == to.page ? to.note->inColumn : static_cast<std::uint32_t>(layout.columns.size());
            for (std::uint32_t column = begin; column < end; ++column) {
                const auto isIn = [column](const auto& each) { return each.inColumn == column; };
                const bool hasText = std::ranges::any_of(layout.items, [&](const PlacedFragment& item) {
                    return item.region == RegionKind::Body && isIn(item);
                });
                // One without text can be too low for a line, under a float.
                const Rect& room = layout.columns[column].rect;
                const bool hasFloat = std::ranges::any_of(layout.floats, [&room](const PlacedFloat& each) {
                    return each.rect.x < room.x + room.width && room.x < each.rect.x + each.rect.width;
                });
                if ((hasText || (layout.columns[column].band == 0 && !hasFloat)) &&
                    std::ranges::none_of(layout.notes, isIn))
                    return true;
            }
        }
        return false;
    }

    void collect(std::size_t index) {
        const PageLayout& page = *state_.pages[index];
        std::map<std::uint32_t, Emu> firstLines; // the end of that of each column; of a row, that of the row
        for (const PlacedFragment& item : page.items) {
            if (item.region != RegionKind::Body || !item.fragment->content)
                continue;
            std::uint32_t row = item.cell;
            while (row != noCell && page.cells[row].around != noCell)
                row = page.cells[row].around;
            for (const PlacedLine& line : item.fragment->lines) {
                const Emu top = row == noCell ? item.origin.y + line.y : page.cells[row].rect.y;
                const Emu end = row == noCell ? top + line.line->height
                                              : page.cells[row].rect.y + page.cells[row].rect.height;
                const Emu first = firstLines.emplace(item.inColumn, end).first->second;
                if (item.isRepeated)
                    continue;
                for (const NoteUse& use : notesOn(state_, *item.fragment->content, *line.line))
                    uses_.push_back({index, item.inColumn, use.story, top <= first});
            }
        }
        for (const PlacedNote& note : page.notes)
            parts_.push_back({index, &note});
    }

    bool isWhole(StoryId story, const std::vector<Part>& parts) const {
        std::map<BlockId, std::uint32_t> ends;
        for (const auto& [index, note] : parts)
            for (std::uint32_t i = 0; i < note->items; ++i) {
                const Fragment& fragment = *state_.pages[index]->items[note->firstItem + i].fragment;
                for (const PlacedLine& line : fragment.lines) {
                    const auto [end, isNew] = ends.try_emplace(fragment.block, 0);
                    if (line.line->begin != end->second)
                        return false;
                    end->second = line.line->end;
                }
            }
        FakeShaper shaper;
        FlowCache cache(shaper);
        const Leaves leaves(*state_.document.stories->find(story), state_.document.finalSection);
        for (const Leaf& leaf : leaves.all) {
            if (!leaf.paragraph || leaf.place.table || cache.isHidden(state_.document, state_.derived, leaf))
                continue;
            const auto end = ends.find(leaf.id());
            if (end == ends.end() ||
                end->second != cache.content(state_.document, state_.derived, leaf)->text.size())
                return false;
        }
        return !ends.empty() ||
               std::ranges::none_of(leaves.all, [](const Leaf& leaf) { return leaf.paragraph; });
    }

    // One line that is too high may lie over what is below it. So may the rest of a table that began in a
    // wider column, over what is beside its own.
    static bool isOverText(const PageLayout& page) {
        const auto end = [](const Rect& rect) { return rect.y + rect.height; };
        for (const PlacedNote& note : page.notes) {
            const auto first = page.items.begin() + note.firstItem;
            const bool isTableRest =
                note.isBegun &&
                std::any_of(first, first + note.items, [](const auto& item) { return item.cell != noCell; });
            const Emu width = isTableRest ? std::min(note.rect.width, page.columns[note.inColumn].rect.width)
                                          : note.rect.width;
            if (end(note.rect) > end(page.body.rect) && note.items > 0 &&
                page.items[note.firstItem].fragment->lines.size() > 1)
                return true;
            for (const PlacedFragment& item : page.items) {
                if (item.region != RegionKind::Body || item.cell != noCell)
                    continue;
                const PlacedLine& last = item.fragment->lines.back();
                const bool isFirst =
                    item.origin.y == page.columns[item.inColumn].rect.y || item.fragment->lines.size() == 1;
                if (!isFirst && item.origin.x < note.rect.x + width &&
                    note.rect.x < item.origin.x + item.width &&
                    item.origin.y + last.y + last.line->height > note.rect.y)
                    return true;
            }
        }
        return false;
    }

    const LayoutState& state_;
    std::vector<Use> uses_;
    std::vector<Part> parts_;
};

// ---- At random ----

// The narrower of the height of a page and the width of a column, in the section that has least.
inline Emu leastRoom(const Document& document) {
    const auto roomOf = [](const SectionProps& section) {
        const auto columns = static_cast<Emu>(std::max(section.columnCount.value_or(1), 1U));
        const Emu width = section.pageWidth.value_or(0) - section.marginLeft.value_or(0) -
                          section.marginRight.value_or(0) - (columns - 1) * section.columnSpacing.value_or(0);
        return std::min(width / columns, section.pageHeight.value_or(0) - section.marginTop.value_or(0) -
                                             section.marginBottom.value_or(0));
    };
    Emu least = roomOf(*document.finalSection);
    for (const auto& [id, paragraph] : paragraphsOf(document))
        if (paragraph->mark.sectionBreak)
            least = std::min(least, roomOf(*paragraph->mark.sectionBreak));
    return least;
}

// The document with more references, to new notes with up to 30 lines, and with other numbers. Where a column
// has room for only a letter or two, notes are short, or there would be thousands of pages.
inline Document withRandomNotes(Document document, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    const bool isTiny = leastRoom(document) < pt(25);
    std::uint64_t next = 9'000'000 + 100'000 * pick(1000); // apart from what other calls made
    std::vector<Story> notes;
    BlockList list = body(document);
    std::size_t left = 5; // paragraphs that get notes: the time of the tests grows with all of their lines
    for (const auto& [id, paragraph] : paragraphsOf(document)) {
        if (left == 0 || pick(4) != 0)
            continue;
        --left;
        list = withParagraph(list, id, [&](Paragraph& each) {
            const std::size_t count = pick(6) == 0 ? 12 : 1 + pick(2);
            std::vector<Piece> pieces;
            for (std::size_t i = 0; i < count; ++i) {
                Story note{{next}, StoryKind::Footnote, {}, {}, {}, pick(4) != 0};
                std::vector<Block> blocks;
                for (std::size_t block = 0; block <= pick(3); ++block) {
                    std::u16string text;
                    for (std::size_t line = pick(isTiny ? 3 : pick(5) == 0 ? 30 : 4); line > 0; --line)
                        text += isTiny ? u"n\n" : u"note text\n";
                    Paragraph made = p(text + u"e");
                    made.id = {next + 1 + block};
                    if (pick(6) == 0)
                        made.props = ref(boxed());
                    blocks.push_back(ref(std::move(made)));
                }
                note.blocks = BlockList(blocks);
                notes.push_back(std::move(note));
                pieces.push_back(obj(NoteRef{{next}, pick(5) == 0}));
                pieces.push_back(r(pick(3) == 0 ? u"\nz" : u"z"));
                next += 10;
            }
            const InlineSlice added = slice(pieces);
            const auto length = static_cast<std::uint32_t>(each.text.size());
            for (Run run : added.runs) {
                run.end += length;
                if (!each.runs.empty() && sameAttributes(each.runs.back(), run))
                    each.runs.pop_back();
                each.runs.push_back(run);
            }
            each.text += added.text;
            each.objects.insert(each.objects.end(), added.objects.begin(), added.objects.end());
        });
    }
    document = withBody(document, list);
    for (Story& note : notes)
        document = withStory(document, std::move(note));
    return withSections(document, [&](SectionProps& each) {
        if (pick(2) != 0)
            return;
        each.footnotes.restart = pick(2) == 0 ? NoteRestart::EachSection : NoteRestart::Never;
        each.footnotes.format = pick(2) == 0 ? NumberFormat::UpperRoman : NumberFormat::LowerLetter;
        each.footnotes.start = static_cast<std::uint32_t>(pick(30));
    });
}

// The document with another text in some of its notes.
inline Document withChangedNotes(Document document, std::mt19937& random) {
    const StoryMap all = *document.stories;
    for (const Ref<Story>& story : all) {
        if (story->kind != StoryKind::Footnote || story->blocks.empty() || random() % 3 != 0)
            continue;
        Story changed = *story;
        const std::size_t index = random() % changed.blocks.size();
        const Block child = changed.blocks.at(index);
        if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&child)) {
            Paragraph copy =
                with(*(*paragraph)->props, p(random() % 2 == 0 ? u"other" : u"more\n1\n2\n3\n4\n5"));
            copy.id = (*paragraph)->id;
            changed.blocks = changed.blocks.replace(index, ref(std::move(copy)));
        }
        document = withStory(document, std::move(changed));
    }
    return document;
}

} // namespace de::test
