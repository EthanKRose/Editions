#include "io/docx/field_scan.h"

#include "io/docx/field_code.h"
#include "io/docx/range_markers.h"
#include "io/docx/revision_reader.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

namespace de {

namespace {

// How far the scan is. The numbers only grow, so what is between two places is told by comparing them.
struct Spot {
    std::size_t paragraph = 0;
    std::size_t inParagraph = 0;  // things in this paragraph so far: content and parts of fields
    std::size_t content = 0;      // things that show, or may
    std::size_t boundaries = 0;   // starts and ends of what is no plain run and cannot be inside a Field
    std::size_t notes = 0;        // references
    std::size_t changes = 0;      // how often the tracked change around a thing was another one
    std::size_t sections = 0;     // that ended
    const void* list = nullptr;   // the element whose blocks these are
    const void* around = nullptr; // the innermost wrapper in the paragraph
    const void* simple = nullptr; // the innermost w:fldSimple
    bool isChanged = false;       // in a tracked change
};

// Whether all from one place to the other is in one paragraph, with the same around it all the way.
bool isStraight(const Spot& from, const Spot& to) {
    return from.paragraph == to.paragraph && from.around == to.around && from.boundaries == to.boundaries &&
           from.changes == to.changes;
}

struct OpenField {
    std::size_t field = 0;
    Spot begin, separate;
    bool isSeparate = false, isPlain = true, isBroken = false;
};

struct Finished {
    OpenField field;
    Spot end;
    const void* before = nullptr;   // the block before the paragraph of the end, if a list can end with it
    std::size_t sectionsBefore = 0; // without one that ended with that block
};

bool isBlank(std::u16string_view text) { return text.find_first_not_of(u" \t\n") == text.npos; }

// What the readers of the story go through, in the same order (StoryReader). Recursive, but no part of a
// file has more levels than Limits::xmlDepth.
class FieldScan {
public:
    explicit FieldScan(DocxReading& document) : document_(document) {}

    void readBlocks(const std::vector<XmlElement>& elements, const void* list, bool maySectionEnd);
    FieldPlans take() { return std::move(plans_); }

private:
    void readRows(const std::vector<XmlElement>& elements);
    void readCells(const std::vector<XmlElement>& elements);
    void readParagraph(const XmlElement& element, bool maySectionEnd);
    void readInline(const XmlElement& element);
    void readChange(const XmlElement& element);
    void readSimple(const XmlElement& element);
    void readInside(const XmlElement& element, const std::vector<XmlElement>& children);
    void readRun(const XmlElement& element);
    void readPart(const XmlElement& element);
    void readCode(const XmlElement& element);

    void meet();        // a part of a field, or content
    void meetContent(); // that shows
    void finish(const OpenField& field, const Spot& end);
    void finishContents(const Finished& contents); // at the end of the paragraph with the end of the list
    static FieldForm formOf(const OpenField& field, const Spot& end);

    DocxReading& document_;
    FieldPlans plans_;
    std::vector<OpenField> open_;    // the innermost last
    std::vector<Finished> contents_; // that ended in this paragraph
    Spot now_;
    // Around what is read now, and around the last thing. A number for each, since names can be long.
    std::size_t change_ = 0, lastChange_ = 0;
    std::unordered_map<std::string, std::size_t> changes_;
    std::vector<const void*> paragraphs_{nullptr}; // the first ones of contents lists, by number
    const void* before_ = nullptr;                 // see Finished
    std::size_t sectionsBefore_ = 0;
};

void FieldScan::readBlocks(const std::vector<XmlElement>& elements, const void* list, bool maySectionEnd) {
    const void* before = nullptr;
    std::size_t sectionsBefore = now_.sections;
    for (const XmlElement& element : elements) {
        const std::size_t sections = now_.sections;
        now_.list = list;
        if (element.is(wordUri, "p")) {
            before_ = before;
            sectionsBefore_ = sectionsBefore;
            readParagraph(element, maySectionEnd);
        } else if (element.is(wordUri, "tbl")) {
            readRows(childrenOf(element));
        } else if (isWrapper(element, false)) {
            readBlocks(partsOf(element).children, element.id(), maySectionEnd);
        } else if (isPassing(element) || MoveRanges::isMarker(element) || RangeMarkers::isMarker(element)) {
            continue;
        }
        // A section in a wrapper ends inside the list unless it ends with the last paragraph of it, which is
        // too rare to look for.
        const bool isParagraph = element.is(wordUri, "p");
        before = isParagraph || isWrapper(element, false) ? element.id() : nullptr;
        sectionsBefore = isParagraph ? sections : now_.sections;
    }
}

void FieldScan::readRows(const std::vector<XmlElement>& elements) {
    for (const XmlElement& element : elements) {
        if (element.is(wordUri, "tr"))
            readCells(childrenOf(element));
        else if (isWrapper(element, false))
            readRows(partsOf(element).children);
    }
}

void FieldScan::readCells(const std::vector<XmlElement>& elements) {
    for (const XmlElement& element : elements) {
        if (element.is(wordUri, "tc"))
            readBlocks(childrenOf(element), element.id(), false);
        else if (isWrapper(element, false))
            readCells(partsOf(element).children);
    }
}

void FieldScan::readParagraph(const XmlElement& element, bool maySectionEnd) {
    ++now_.paragraph;
    now_.inParagraph = 0;
    paragraphs_.push_back(element.id());
    for (XmlElement child = element.firstChild(); child; child = child.next())
        if (!child.is(wordUri, "pPr"))
            readInline(child);
    for (const Finished& each : std::exchange(contents_, {}))
        finishContents(each);
    const XmlElement look = maySectionEnd ? element.child(wordUri, "pPr") : XmlElement();
    if (look && look.child(wordUri, "sectPr"))
        ++now_.sections;
}

void FieldScan::readInline(const XmlElement& element) {
    if (element.is(wordUri, "r")) {
        readRun(element);
    } else if (isChange(element)) {
        readChange(element);
    } else if (element.is(wordUri, "fldSimple")) {
        readSimple(element);
    } else if (element.is(wordUri, "hyperlink")) {
        readInside(element, childrenOf(element));
    } else if (isWrapper(element, true)) {
        readInside(element, partsOf(element).children);
    } else if (MoveRanges::isMarker(element)) {
        ++now_.boundaries;
    } else if (!isPassing(element) && !RangeMarkers::isMarker(element)) {
        meetContent();
        ++now_.boundaries; // it is in no run, so it cannot be in an instruction that is kept
    }
}

// A field that is inside one, or has the same one in several elements around it, still is one field.
void FieldScan::readChange(const XmlElement& element) {
    std::string change = std::to_string(change_);
    change.append(" ").append(element.localName());
    for (const std::string_view name : {"author", "date"})
        change.append("\n").append(element.attribute(wordUri, name).value_or(""));
    const std::size_t outer = change_;
    change_ = changes_.emplace(std::move(change), changes_.size() + 1).first->second;
    for (XmlElement child = element.firstChild(); child; child = child.next())
        readInline(child);
    change_ = outer;
}

void FieldScan::readInside(const XmlElement& element, const std::vector<XmlElement>& children) {
    ++now_.boundaries;
    const void* const outer = std::exchange(now_.around, element.id());
    for (const XmlElement& child : children)
        readInline(child);
    now_.around = outer;
    ++now_.boundaries;
}

void FieldScan::readSimple(const XmlElement& element) {
    meetContent();
    const std::size_t number = plans_.fields.size();
    plans_.parts.emplace(element.id(), number);
    document_.countKept(sizeof(FieldPlan) + sizeof(Field)); // as below
    FieldPlan plan;
    plan.begin = element;
    plan.instruction = legalUtf16(element.attribute(wordUri, "instr").value_or(""));
    plans_.fields.push_back(std::move(plan));

    const void* const outer = std::exchange(now_.simple, element.id());
    ++now_.boundaries; // what readInside() counts first, so that the places inside can be compared
    const Spot before = now_;
    --now_.boundaries;
    const WrapperParts parts = partsOf(element);
    readInside(element, parts.children);
    now_.simple = outer;

    Spot after = now_;
    --after.boundaries;
    FieldPlan& read = plans_.fields[number];
    const FieldSpec spec = specOf(read.instruction);
    const bool hasData = element.child(wordUri, "fldData").operator bool();
    if (hasData || isBlank(read.instruction) || spec.kind == FieldKind::Toc ||
        before.changes != after.changes)
        return;
    if (after.content != before.content && linkOf(read.instruction))
        read.form = FieldForm::Link;
    else if (before.boundaries == after.boundaries && before.notes == after.notes)
        read.form = FieldForm::Field;
}

void FieldScan::readRun(const XmlElement& element) {
    for (XmlElement child = element.firstChild(); child; child = child.next()) {
        if (child.is(wordUri, "fldChar"))
            readPart(child);
        else if (child.is(wordUri, "instrText") || child.is(wordUri, "delInstrText"))
            readCode(child);
        else if (child.is(wordUri, "commentReference") || child.is(wordUri, "annotationRef") ||
                 child.is(wordUri, "footnoteRef"))
            ++now_.notes;
        else if (!child.is(wordUri, "rPr") && !isPassing(child)) {
            meetContent();
            if (child.is(wordUri, "footnoteReference"))
                ++now_.notes;
        }
    }
}

void FieldScan::meet() {
    ++now_.inParagraph;
    if (change_ != lastChange_) {
        ++now_.changes;
        lastChange_ = change_;
    }
    now_.isChanged = change_ != 0;
}

void FieldScan::meetContent() {
    meet();
    ++now_.content;
    if (!open_.empty() && !open_.back().isSeparate)
        open_.back().isPlain = false;
}

void FieldScan::readCode(const XmlElement& element) {
    if (open_.empty() || open_.back().isSeparate) {
        meetContent();
        return;
    }
    meet();
    plans_.fields[open_.back().field].instruction += legalUtf16(element.text());
}

void FieldScan::readPart(const XmlElement& element) {
    const std::string_view type = element.attribute(wordUri, "fldCharType").value_or("");
    if (type == "begin") {
        if (!open_.empty() && !open_.back().isSeparate)
            open_.back().isPlain = false;
        meet();
        OpenField field;
        field.field = plans_.fields.size();
        field.begin = now_;
        field.isPlain = !element.firstChild(); // the data of a form
        open_.push_back(field);
        const std::size_t most = document_.limits.document.fieldNesting;
        if (open_.size() > most)
            document_.refuse("nesting of fields", most);
        plans_.parts.emplace(element.id(), field.field);
        document_.countKept(sizeof(FieldPlan) + sizeof(Field)); // a few bytes in the file make one
        FieldPlan plan;
        plan.begin = element;
        plans_.fields.push_back(std::move(plan));
        return;
    }
    if (open_.empty() || (type != "separate" && type != "end")) {
        meetContent();
        return;
    }
    meet();
    OpenField& field = open_.back();
    FieldPlan& plan = plans_.fields[field.field];
    plans_.parts.emplace(element.id(), field.field);
    if (type == "separate") {
        field.isBroken = field.isBroken || field.isSeparate;
        if (!field.isSeparate) {
            field.isSeparate = true;
            field.separate = now_;
            plan.separate = element;
        }
        return;
    }
    plan.end = element;
    const OpenField ended = field;
    open_.pop_back();
    if (!ended.isBroken)
        finish(ended, now_);
}

void FieldScan::finish(const OpenField& field, const Spot& end) {
    FieldPlan& plan = plans_.fields[field.field];
    // In the instruction of another field it is a part of that, piece by piece.
    const bool isInCode = std::ranges::any_of(open_, [](const OpenField& each) { return !each.isSeparate; });
    if (!isInCode && field.isPlain && specOf(plan.instruction).kind == FieldKind::Toc) {
        contents_.push_back({field, end, before_, sectionsBefore_});
        return;
    }
    plan.form = formOf(field, end);
    if (!field.isPlain || field.begin.paragraph != end.paragraph)
        return;
    const Spot& codeEnd = field.isSeparate ? field.separate : end;
    const bool isNamed = !isBlank(plan.instruction);
    if (isNamed && field.isSeparate && field.separate.content != end.content &&
        field.separate.around == end.around && isStraight(field.begin, codeEnd) && linkOf(plan.instruction))
        plan.form = FieldForm::Link;
    else if (isNamed && isStraight(field.begin, end) && field.begin.notes == end.notes)
        plan.form = FieldForm::Field;
}

FieldForm FieldScan::formOf(const OpenField& field, const Spot& end) {
    const std::size_t shown = field.isSeparate ? end.content - field.separate.content : 0;
    if (shown == 0 && isStraight(field.begin, end) && field.begin.notes == end.notes)
        return FieldForm::Whole;
    if (field.isSeparate && isStraight(field.begin, field.separate) &&
        field.begin.notes == field.separate.notes && field.begin.simple == end.simple)
        return FieldForm::Markers;
    const bool isInOne =
        field.begin.simple == end.simple && (!field.isSeparate || field.separate.simple == end.simple);
    return isInOne ? FieldForm::Loose : FieldForm::Pieces;
}

void FieldScan::finishContents(const Finished& contents) {
    const auto& [field, end, before, sectionsBefore] = contents;
    FieldPlan& plan = plans_.fields[field.field];
    plan.form = formOf(field, end);
    const auto isBare = [](const Spot& spot) { return spot.around == nullptr && !spot.isChanged; };
    if (!field.isSeparate || !isStraight(field.begin, field.separate) || !isBare(field.begin) ||
        !isBare(field.separate) || !isBare(end) || field.begin.inParagraph != 1 ||
        field.begin.list != end.list || end.inParagraph != now_.inParagraph)
        return;
    const bool isAlone = end.inParagraph == 1 && end.paragraph != field.begin.paragraph;
    const void* last = nullptr;
    if (isAlone && before != nullptr && sectionsBefore == field.begin.sections)
        last = before;
    else if (end.sections == field.begin.sections)
        last = paragraphs_.back();
    if (last == nullptr)
        return;
    plan.form = FieldForm::Contents;
    plans_.blocks.emplace(paragraphs_[field.begin.paragraph], FieldPlans::ContentsPlan{last, field.field});
}

} // namespace

const FieldPlan* FieldPlans::find(const XmlElement& part) const {
    const auto found = parts.find(part.id());
    return found == parts.end() ? nullptr : &fields[found->second];
}

FieldPlans planFields(const XmlElement& story, bool isBody, DocxReading& document) {
    FieldScan scan(document);
    scan.readBlocks(childrenOf(story), story.id(), isBody);
    return scan.take();
}

} // namespace de
